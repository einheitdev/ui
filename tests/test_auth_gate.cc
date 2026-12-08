/// @file test_auth_gate.cc
/// @brief The authentication gate against a live server: what an
/// anonymous caller can reach before and after the first account
/// exists, the login round trip, the limiter, and WebSocket upgrades.
// Copyright (c) 2026 Einheit Networks

#include <arpa/inet.h>
#include <crow.h>
#include <gtest/gtest.h>
#include <httplib.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <future>
#include <memory>
#include <string>

#include "einheit/ui/app.h"
#include "einheit/ui/auth/authenticator.h"
#include "einheit/ui/auth/gate.h"
#include "einheit/ui/auth/password.h"
#include "einheit/ui/auth/routes.h"
#include "einheit/ui/auth/user_store.h"
#include "einheit/ui/render/template_engine.h"
#include "einheit/ui/route.h"
#include "einheit/ui/server.h"
#include "einheit/ui/stream.h"

namespace einheit::ui::auth {
namespace {

namespace fs = std::filesystem;

auto TestPort() -> std::uint16_t {
  return static_cast<std::uint16_t>(21000 + (::getpid() % 19000));
}

constexpr const char *kPassword = "the right password";

// A gated app with one data route, one public asset, the framework's
// /events socket and the login routes, on a loopback port.
class GatedServer {
 public:
  explicit GatedServer(
      const fs::path &users, int max_failures = 3,
      std::function<SetupResult(const SetupAsk &)> setup = {},
      bool hsts = false)
      : port_(TestPort()),
        engine_(render::TemplateEngineConfig{
            .search_paths = {EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR}}),
        events_(engine_) {
    AuthenticatorConfig acfg;
    acfg.users_path = users.string();
    acfg.reload_interval = std::chrono::milliseconds(0);
    acfg.dummy_cost = MinimumCost();
    acfg.rate.max_failures = max_failures;
    auth_ = std::make_unique<Authenticator>(acfg);

    ServerConfig cfg;
    cfg.install_signals = false;
    EXPECT_TRUE(Configure(app_, cfg).has_value());
    GateConfig gcfg;
    gcfg.product = "testprod";
    gcfg.setup_command = "testprod-cli set ui user <name> role admin";
    gcfg.public_paths = {"/public.css"};
    gcfg.landing = [](const std::string &user) -> std::string {
      if (user == "carol") return "/data";
      if (user == "mallory") return "//evil.example";
      return "";
    };
    gcfg.setup = std::move(setup);
    gcfg.hsts = hsts;
    InstallAuth(app_, *auth_, &engine_, gcfg);

    CROW_ROUTE(app_, "/")([] { return crow::response(200, "root data"); });
    CROW_ROUTE(app_, "/data")
    ([] { return crow::response(200, "secret table"); });
    CROW_ROUTE(app_, "/whoami")([] {
      auto p = CurrentPrincipal();
      return crow::response(
          200, p ? std::format("{}:{}", p->user, RoleName(p->role))
                 : std::string("nobody"));
    });
    CROW_ROUTE(app_, "/csrf")([] {
      return crow::response(200, CurrentCsrfToken());
    });
    CROW_ROUTE(app_, "/act").methods(crow::HTTPMethod::Post)(
        [] { return crow::response(200, "acted"); });
    CROW_ROUTE(app_, "/public.css")
    ([] { return crow::response(200, "body{}"); });
    events_.Mount(app_);
    // A socket that acts for its caller: what onaccept is told.
    CROW_WEBSOCKET_ROUTE(app_, "/ws-who")
        .onaccept([this](const crow::request &req, void ** /*data*/) {
          seen_ = UpgradeCallerOf(GateOf(app_), req);
          return seen_.has_value();
        })
        .onopen([](crow::websocket::connection & /*conn*/) {})
        .onclose([](crow::websocket::connection & /*conn*/,
                    const std::string & /*reason*/, uint16_t /*code*/) {})
        .onmessage([](crow::websocket::connection & /*conn*/,
                      const std::string & /*data*/, bool /*binary*/) {});
    InstallNotFound(app_, &engine_);

    app_.bindaddr("127.0.0.1").port(port_);
    fut_ = app_.run_async();
    app_.wait_for_server_start();
  }

  ~GatedServer() {
    app_.stop();
    if (fut_.valid()) fut_.wait();
  }

  auto Client() -> httplib::Client {
    httplib::Client c("127.0.0.1", port_);
    c.set_connection_timeout(std::chrono::seconds(2));
    c.set_read_timeout(std::chrono::seconds(5));
    return c;
  }

  auto Port() const -> std::uint16_t { return port_; }

  /// What the last upgrade of /ws-who was told about its caller.
  auto Seen() const -> std::optional<UpgradeCaller> { return seen_; }

  /// The gate, for asking about a session.
  auto GateState() -> std::shared_ptr<auth::GateState> {
    return GateOf(app_);
  }

 private:
  std::optional<UpgradeCaller> seen_;
  std::uint16_t port_;
  render::TemplateEngine engine_;
  EventStream events_;
  std::unique_ptr<Authenticator> auth_;
  App app_;
  std::future<void> fut_;
};

class Gate : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           std::format("einheit-ui-gate-{}", ::getpid());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  auto Users() const -> fs::path { return dir_ / "ui-users"; }

  auto AddUser(const std::string &name, Role role) -> void {
    auto existing = LoadUsersFile(Users().string());
    auto users = existing ? *existing : std::vector<UserRecord>{};
    UpsertUser(users, {.name = name,
                       .role = role,
                       .hash = *HashPassword(kPassword, MinimumCost())});
    ASSERT_TRUE(WriteUsersFile(Users().string(), users).has_value());
  }

  // What a browser holds after loading the login page: the form's
  // CSRF token and the cookie that repeats it.
  struct LoginForm {
    std::string token;
    std::string cookie;
  };

  static auto LoadLoginForm(httplib::Client &c) -> LoginForm {
    LoginForm f;
    auto page = c.Get("/login");
    if (!page) return f;
    const auto set = page->get_header_value("Set-Cookie");
    f.cookie = set.substr(0, set.find(';'));
    const std::string field = "name=\"csrf\" value=\"";
    const auto at = page->body.find(field);
    if (at == std::string::npos) return f;
    const auto from = at + field.size();
    f.token = page->body.substr(from, page->body.find('"', from) - from);
    return f;
  }

  // Post the login form as a browser would: token and cookie both.
  static auto PostLogin(httplib::Client &c, httplib::Params params)
      -> httplib::Result {
    const auto form = LoadLoginForm(c);
    params.emplace("csrf", form.token);
    return c.Post("/login", httplib::Headers{{"Cookie", form.cookie}},
                  params);
  }

  // Log in and return the Cookie header value to send back.
  static auto LogIn(httplib::Client &c, const std::string &user,
                    const std::string &pw) -> std::string {
    auto r = PostLogin(c, {{"user", user}, {"password", pw}});
    if (!r || r->status != 303) return {};
    const auto set = r->get_header_value("Set-Cookie");
    return set.substr(0, set.find(';'));
  }

  // The session's CSRF token, read from a page that renders it.
  static auto SessionCsrf(httplib::Client &c, const std::string &cookie)
      -> std::string {
    auto r = c.Get("/csrf", {{"Cookie", cookie}});
    return r ? r->body : std::string();
  }

  fs::path dir_;
};

// Send a WebSocket upgrade by hand and report whether the server
// switched protocols.
auto TryUpgrade(std::uint16_t port, const std::string &path,
                const std::string &extra_headers) -> bool {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  timeval tv{.tv_sec = 2, .tv_usec = 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
    ::close(fd);
    return false;
  }
  const auto req = std::format(
      "GET {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
      "Sec-WebSocket-Version: 13\r\n{}\r\n",
      path, port, extra_headers);
  (void)::send(fd, req.data(), req.size(), MSG_NOSIGNAL);
  char buf[512] = {};
  const auto n = ::recv(fd, buf, sizeof(buf) - 1, 0);
  ::close(fd);
  return n > 0 && std::string(buf, static_cast<std::size_t>(n))
                          .starts_with("HTTP/1.1 101");
}

TEST(GateHelpers, CookieValue) {
  EXPECT_EQ(CookieValue("a=1; einheit_session=tok; b=2", "einheit_session"),
            "tok");
  EXPECT_EQ(CookieValue("einheit_session=\"q\"", "einheit_session"), "q");
  EXPECT_EQ(CookieValue("xeinheit_session=1", "einheit_session"), "");
  EXPECT_EQ(CookieValue("", "einheit_session"), "");
  EXPECT_EQ(CookieValue("junk; ;=;", "einheit_session"), "");
}

TEST(GateHelpers, SafeNextStaysOnSite) {
  EXPECT_EQ(SafeNext("/policy?x=1"), "/policy?x=1");
  EXPECT_EQ(SafeNext(""), "/");
  EXPECT_EQ(SafeNext("https://evil.example/"), "/");
  EXPECT_EQ(SafeNext("//evil.example/"), "/");
  EXPECT_EQ(SafeNext("/\\evil.example"), "/");
  EXPECT_EQ(SafeNext("/a\r\nSet-Cookie: x"), "/");
  EXPECT_EQ(SafeNext("/login?next=/"), "/");
}

TEST(GateHelpers, SameOrigin) {
  EXPECT_TRUE(SameOrigin("", "box:443"));
  EXPECT_TRUE(SameOrigin("https://box:443", "box:443"));
  EXPECT_TRUE(SameOrigin("https://BOX:443", "box:443"));
  EXPECT_FALSE(SameOrigin("https://evil:443", "box:443"));
  EXPECT_FALSE(SameOrigin("null", "box:443"));
  EXPECT_FALSE(SameOrigin("https://box:443", ""));
}

TEST(GateHelpers, CookieAttributes) {
  GateConfig plain;
  const auto c = SessionCookie(plain, "TOK");
  EXPECT_EQ(c, "einheit_session=TOK; Path=/; HttpOnly; SameSite=Strict");
  GateConfig tls;
  tls.secure_cookie = true;
  EXPECT_EQ(SessionCookie(tls, "TOK"),
            "__Host-einheit_session=TOK; Path=/; HttpOnly; SameSite=Strict; "
            "Secure");
  EXPECT_NE(ClearedCookie(tls).find("Max-Age=0"), std::string::npos);
  EXPECT_NE(ClearedCookie(tls).find("Secure"), std::string::npos);
}

TEST_F(Gate, WithoutAnAccountOnlyTheSetupPageAnswers) {
  GatedServer srv(Users());
  auto c = srv.Client();
  for (const auto *path : {"/", "/data", "/login", "/whoami"}) {
    auto r = c.Get(path);
    ASSERT_TRUE(r) << path;
    EXPECT_EQ(r->status, 503) << path;
    EXPECT_EQ(r->body.find("secret table"), std::string::npos);
    EXPECT_NE(r->body.find("testprod-cli set ui user"), std::string::npos)
        << path;
  }
  auto json = c.Get("/data", {{"Accept", "application/json"}});
  ASSERT_TRUE(json);
  EXPECT_EQ(json->status, 503);
  EXPECT_NE(json->body.find("no_ui_users"), std::string::npos);
  // Logging in is refused too; there is nothing to log in against.
  auto post = c.Post("/login", httplib::Params{{"user", "admin"},
                                               {"password", "admin"}});
  ASSERT_TRUE(post);
  EXPECT_EQ(post->status, 503);
  // The page's own stylesheet is served.
  auto css = c.Get("/public.css");
  ASSERT_TRUE(css);
  EXPECT_EQ(css->status, 200);
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/events", ""));
}

TEST_F(Gate, AnonymousCallersAreSentToLogin) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  auto page = c.Get("/data?x=1");
  ASSERT_TRUE(page);
  EXPECT_EQ(page->status, 303);
  EXPECT_EQ(page->get_header_value("Location"), "/login?next=%2Fdata%3Fx%3D1");
  EXPECT_EQ(page->body.find("secret table"), std::string::npos);

  auto hx = c.Get("/data", {{"HX-Request", "true"}});
  ASSERT_TRUE(hx);
  EXPECT_EQ(hx->status, 401);
  EXPECT_EQ(hx->get_header_value("HX-Redirect"), "/login");

  auto json = c.Get("/data", {{"Accept", "application/json"}});
  ASSERT_TRUE(json);
  EXPECT_EQ(json->status, 401);
  EXPECT_NE(json->body.find("unauthenticated"), std::string::npos);

  auto post = c.Post("/act", "", "text/plain");
  ASSERT_TRUE(post);
  EXPECT_EQ(post->status, 401);

  // A path no route has is answered like any other: an anonymous
  // caller cannot tell which paths exist.
  auto missing = c.Get("/no-such-route");
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->status, 303);
  EXPECT_EQ(missing->get_header_value("Location"),
            "/login?next=%2Fno-such-route");
  auto deep = c.Get("/no/such/route");
  ASSERT_TRUE(deep);
  EXPECT_EQ(deep->status, 303);
  auto missing_post = c.Post("/no-such-route", "", "text/plain");
  ASSERT_TRUE(missing_post);
  EXPECT_EQ(missing_post->status, 401);
  auto missing_head = c.Head("/no-such-route");
  ASSERT_TRUE(missing_head);
  EXPECT_EQ(missing_head->status, 303);

  auto login = c.Get("/login");
  ASSERT_TRUE(login);
  EXPECT_EQ(login->status, 200);
  EXPECT_NE(login->body.find("name=\"password\""), std::string::npos);
  EXPECT_EQ(login->get_header_value("X-Frame-Options"), "DENY");
}

TEST_F(Gate, LoginOpensASessionAndLogoutEndsIt) {
  AddUser("alice", Role::Operator);
  GatedServer srv(Users());
  auto c = srv.Client();
  auto r = PostLogin(c, {{"user", "alice"},
                         {"password", kPassword},
                         {"next", "/data"}});
  ASSERT_TRUE(r);
  ASSERT_EQ(r->status, 303);
  EXPECT_EQ(r->get_header_value("Location"), "/data");
  const auto set = r->get_header_value("Set-Cookie");
  EXPECT_NE(set.find("HttpOnly"), std::string::npos);
  EXPECT_NE(set.find("SameSite=Strict"), std::string::npos);
  // Plain HTTP: no Secure, or the browser would never send it back.
  EXPECT_EQ(set.find("Secure"), std::string::npos);
  const auto cookie = set.substr(0, set.find(';'));

  auto data = c.Get("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(data);
  EXPECT_EQ(data->status, 200);
  EXPECT_EQ(data->body, "secret table");
  EXPECT_EQ(data->get_header_value("Cache-Control"), "no-store");

  auto who = c.Get("/whoami", {{"Cookie", cookie}});
  ASSERT_TRUE(who);
  EXPECT_EQ(who->body, "alice:operator");

  // An open redirect through `next` is not possible.
  auto evil = PostLogin(c, {{"user", "alice"},
                            {"password", kPassword},
                            {"next", "//evil.example"}});
  ASSERT_TRUE(evil);
  EXPECT_EQ(evil->get_header_value("Location"), "/");

  // A path no route has, asked for by someone logged in, is a 404.
  auto missing = c.Get("/no-such-route", {{"Cookie", cookie}});
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->status, 404);
  // The rule that answers it shadows no real route, for any method: a
  // HEAD of a page is still that page's.
  auto head = c.Head("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(head);
  EXPECT_EQ(head->status, 200);
  auto head_missing = c.Head("/no-such-route", {{"Cookie", cookie}});
  ASSERT_TRUE(head_missing);
  EXPECT_EQ(head_missing->status, 404);
  auto public_head = c.Head("/public.css");
  ASSERT_TRUE(public_head);
  EXPECT_EQ(public_head->status, 200);

  // Logging out changes something, so it needs the session's token.
  auto bare = c.Post("/logout", httplib::Headers{{"Cookie", cookie}}, "",
                     "application/x-www-form-urlencoded");
  ASSERT_TRUE(bare);
  EXPECT_EQ(bare->status, 403);
  auto still = c.Get("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(still);
  EXPECT_EQ(still->status, 200);

  auto out = c.Post("/logout", httplib::Headers{{"Cookie", cookie}},
                    "csrf=" + SessionCsrf(c, cookie),
                    "application/x-www-form-urlencoded");
  ASSERT_TRUE(out);
  EXPECT_EQ(out->status, 303);
  EXPECT_NE(out->get_header_value("Set-Cookie").find("Max-Age=0"),
            std::string::npos);
  auto after = c.Get("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(after);
  EXPECT_EQ(after->status, 303);
}

TEST_F(Gate, ALoginGoingNowhereLandsWhereTheProductSaysThatUserStarts) {
  AddUser("alice", Role::Operator);
  AddUser("carol", Role::Viewer);
  AddUser("mallory", Role::Viewer);
  GatedServer srv(Users());
  auto c = srv.Client();
  const auto lands = [&](const std::string &user, const std::string &next) {
    auto r = PostLogin(c, {{"user", user},
                           {"password", kPassword},
                           {"next", next}});
    EXPECT_TRUE(r);
    return r ? r->get_header_value("Location") : std::string();
  };
  // The product names a start page for carol, and none for alice.
  EXPECT_EQ(lands("carol", "/"), "/data");
  EXPECT_EQ(lands("alice", "/"), "/");
  // Sent to a page, a login goes to that page whatever the start is.
  EXPECT_EQ(lands("carol", "/whoami"), "/whoami");
  // A start page is held to this site like any other destination.
  EXPECT_EQ(lands("mallory", "/"), "/");
}

TEST_F(Gate, WrongPasswordIsRefusedThenRateLimited) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users(), /*max_failures=*/3);
  auto c = srv.Client();
  for (int i = 0; i < 3; ++i) {
    auto r = PostLogin(c, {{"user", "alice"}, {"password", "wrong guess"}});
    ASSERT_TRUE(r);
    EXPECT_EQ(r->status, 401) << i;
    EXPECT_TRUE(r->get_header_value("Set-Cookie").empty());
    EXPECT_NE(r->body.find("Wrong user name or password"), std::string::npos);
  }
  auto limited = PostLogin(c, {{"user", "alice"}, {"password", kPassword}});
  ASSERT_TRUE(limited);
  EXPECT_EQ(limited->status, 429);
  EXPECT_FALSE(limited->get_header_value("Retry-After").empty());
  EXPECT_TRUE(limited->get_header_value("Set-Cookie").empty());
}

TEST_F(Gate, ASessionThatEndedIsToldSoAndAFirstVisitIsNot) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  auto first = c.Get("/data");
  ASSERT_TRUE(first);
  EXPECT_EQ(first->get_header_value("Location"), "/login?next=%2Fdata");
  auto stale = c.Get("/data", {{"Cookie", "einheit_session=gone"}});
  ASSERT_TRUE(stale);
  EXPECT_EQ(stale->get_header_value("Location"),
            "/login?next=%2Fdata&expired=1");
  auto page = c.Get("/login?next=%2Fdata&expired=1");
  ASSERT_TRUE(page);
  EXPECT_EQ(page->status, 200);
  EXPECT_NE(page->body.find("Your session ended"), std::string::npos);
  // The way back is kept.
  EXPECT_NE(page->body.find("name=\"next\" value=\"/data\""),
            std::string::npos);
  auto plain = c.Get("/login");
  ASSERT_TRUE(plain);
  EXPECT_EQ(plain->body.find("Your session ended"), std::string::npos);
}

TEST_F(Gate, ForgedOrStaleCookiesAreRefused) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  for (const auto *cookie :
       {"einheit_session=", "einheit_session=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                            "AAAAAAAAAAAAA",
        "einheit_session=../../etc/passwd"}) {
    auto r = c.Get("/data", {{"Cookie", cookie}});
    ASSERT_TRUE(r);
    EXPECT_EQ(r->status, 303) << cookie;
  }
}

TEST_F(Gate, CrossOriginPostIsRefused) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  const auto cookie = LogIn(c, "alice", kPassword);
  ASSERT_FALSE(cookie.empty());
  auto r = c.Post("/act",
                  httplib::Headers{{"Cookie", cookie},
                                   {"Origin", "https://evil.example"}},
                  "", "text/plain");
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, 403);
  auto ok = c.Post("/act",
                   httplib::Headers{{"Cookie", cookie},
                                    {"X-CSRF-Token", SessionCsrf(c, cookie)}},
                   "", "text/plain");
  ASSERT_TRUE(ok);
  EXPECT_EQ(ok->status, 200);
}

TEST_F(Gate, APostNeedsTheSessionsCsrfToken) {
  AddUser("alice", Role::Admin);
  AddUser("bob", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  const auto cookie = LogIn(c, "alice", kPassword);
  ASSERT_FALSE(cookie.empty());
  const auto token = SessionCsrf(c, cookie);
  ASSERT_EQ(token.size(), 64U);

  // Same origin, a live session, and no token: refused.
  auto none = c.Post("/act", httplib::Headers{{"Cookie", cookie}}, "",
                     "text/plain");
  ASSERT_TRUE(none);
  EXPECT_EQ(none->status, 403);
  EXPECT_NE(none->body.find("CSRF"), std::string::npos);

  auto wrong = c.Post("/act",
                      httplib::Headers{{"Cookie", cookie},
                                       {"X-CSRF-Token", std::string(64, 'a')}},
                      "", "text/plain");
  ASSERT_TRUE(wrong);
  EXPECT_EQ(wrong->status, 403);

  // Another session's token is not this session's.
  const auto bob = LogIn(c, "bob", kPassword);
  ASSERT_FALSE(bob.empty());
  auto crossed = c.Post("/act",
                        httplib::Headers{{"Cookie", cookie},
                                         {"X-CSRF-Token", SessionCsrf(c, bob)}},
                        "", "text/plain");
  ASSERT_TRUE(crossed);
  EXPECT_EQ(crossed->status, 403);

  // The header HTMX sends, and the field a plain form carries, in
  // either encoding a form has.
  auto header = c.Post("/act",
                       httplib::Headers{{"Cookie", cookie},
                                        {"X-CSRF-Token", token}},
                       "", "text/plain");
  ASSERT_TRUE(header);
  EXPECT_EQ(header->status, 200);
  auto field = c.Post("/act", httplib::Headers{{"Cookie", cookie}},
                      "x=1&csrf=" + token,
                      "application/x-www-form-urlencoded");
  ASSERT_TRUE(field);
  EXPECT_EQ(field->status, 200);
  httplib::MultipartFormDataItems parts = {{"csrf", token, "", ""}};
  auto multipart =
      c.Post("/act", httplib::Headers{{"Cookie", cookie}}, parts);
  ASSERT_TRUE(multipart);
  EXPECT_EQ(multipart->status, 200);

  // Reading needs none.
  auto get = c.Get("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(get);
  EXPECT_EQ(get->status, 200);
}

TEST_F(Gate, TheLoginFormCarriesItsOwnCsrfToken) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  const auto form = LoadLoginForm(c);
  ASSERT_EQ(form.token.size(), 64U);
  EXPECT_NE(form.cookie.find("einheit_session_csrf="), std::string::npos);

  // The right password without the token logs nobody in: a page on
  // another site can post this form, and cannot read the token.
  auto bare = c.Post("/login", httplib::Params{{"user", "alice"},
                                               {"password", kPassword}});
  ASSERT_TRUE(bare);
  EXPECT_EQ(bare->status, 403);
  EXPECT_NE(bare->body.find("expired"), std::string::npos);

  // The field without the cookie, and a field that is not the cookie.
  auto no_cookie =
      c.Post("/login", httplib::Params{{"user", "alice"},
                                       {"password", kPassword},
                                       {"csrf", form.token}});
  ASSERT_TRUE(no_cookie);
  EXPECT_EQ(no_cookie->status, 403);
  auto mismatch = c.Post("/login", httplib::Headers{{"Cookie", form.cookie}},
                         httplib::Params{{"user", "alice"},
                                         {"password", kPassword},
                                         {"csrf", std::string(64, 'b')}});
  ASSERT_TRUE(mismatch);
  EXPECT_EQ(mismatch->status, 403);

  // A caller that already holds the cookie is not handed a new one,
  // so a second tab does not invalidate the first tab's form.
  auto again = c.Get("/login", {{"Cookie", form.cookie}});
  ASSERT_TRUE(again);
  EXPECT_TRUE(again->get_header_value("Set-Cookie").empty());
  EXPECT_NE(again->body.find(form.token), std::string::npos);
}

TEST_F(Gate, LoginReadsMultipartAndRefusesWhatItCannotRead) {
  AddUser("alice", Role::Admin);
  GatedServer srv(Users());
  auto c = srv.Client();
  const auto form = LoadLoginForm(c);

  // `curl -F` and a form with enctype=multipart/form-data send this.
  // It used to be answered 401 "wrong user name or password".
  httplib::MultipartFormDataItems parts = {
      {"user", "alice", "", ""},
      {"password", kPassword, "", ""},
      {"csrf", form.token, "", ""},
      {"next", "/data", "", ""},
  };
  auto ok = c.Post("/login", httplib::Headers{{"Cookie", form.cookie}}, parts);
  ASSERT_TRUE(ok);
  EXPECT_EQ(ok->status, 303);
  EXPECT_EQ(ok->get_header_value("Location"), "/data");
  EXPECT_NE(ok->get_header_value("Set-Cookie").find("einheit_session="),
            std::string::npos);

  // JSON is not a form: said so, with the types that are.
  auto json = c.Post("/login", httplib::Headers{{"Cookie", form.cookie}},
                     R"({"user":"alice","password":"x"})",
                     "application/json");
  ASSERT_TRUE(json);
  EXPECT_EQ(json->status, 415);
  EXPECT_NE(json->body.find("multipart/form-data"), std::string::npos);
  EXPECT_TRUE(json->get_header_value("Set-Cookie").empty());

  auto broken = c.Post("/login", httplib::Headers{{"Cookie", form.cookie}},
                       "no boundary in here",
                       "multipart/form-data; boundary=xyz");
  ASSERT_TRUE(broken);
  EXPECT_EQ(broken->status, 400);
}

TEST_F(Gate, WebSocketNeedsASession) {
  AddUser("alice", Role::Viewer);
  GatedServer srv(Users());
  auto c = srv.Client();
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/events", ""));
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/events",
                          "Cookie: einheit_session=forged\r\n"));
  const auto cookie = LogIn(c, "alice", kPassword);
  ASSERT_FALSE(cookie.empty());
  EXPECT_TRUE(
      TryUpgrade(srv.Port(), "/events", "Cookie: " + cookie + "\r\n"));
  // Cross-site WebSocket hijacking: a valid cookie from a foreign page.
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/events",
                          "Cookie: " + cookie +
                              "\r\nOrigin: https://evil.example\r\n"));
  // The server is still serving after the refusals.
  auto r = c.Get("/data", {{"Cookie", cookie}});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, 200);
}

TEST_F(Gate, ASocketThatActsForItsCallerKnowsWhoAndTheirToken) {
  AddUser("alice", Role::Operator);
  GatedServer srv(Users());
  auto c = srv.Client();
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/ws-who", ""));
  EXPECT_FALSE(srv.Seen().has_value());
  const auto cookie = LogIn(c, "alice", kPassword);
  ASSERT_FALSE(cookie.empty());
  EXPECT_FALSE(TryUpgrade(srv.Port(), "/ws-who",
                          "Cookie: " + cookie +
                              "\r\nOrigin: https://evil.example\r\n"));
  EXPECT_FALSE(srv.Seen().has_value());
  ASSERT_TRUE(
      TryUpgrade(srv.Port(), "/ws-who", "Cookie: " + cookie + "\r\n"));
  const auto seen = srv.Seen();
  ASSERT_TRUE(seen.has_value());
  EXPECT_EQ(seen->principal.user, "alice");
  EXPECT_EQ(seen->principal.role, Role::Operator);
  EXPECT_EQ(seen->csrf, SessionCsrf(c, cookie));
  EXPECT_TRUE(TokensEqual(seen->csrf, SessionCsrf(c, cookie)));
  // The session is asked about while the socket is open, and ends with
  // the logout.
  ASSERT_TRUE(SessionPrincipal(srv.GateState(), seen->session));
  EXPECT_FALSE(SessionPrincipal(srv.GateState(), "forged"));
  auto out = c.Post("/logout", httplib::Headers{{"Cookie", cookie}},
                    "csrf=" + seen->csrf,
                    "application/x-www-form-urlencoded");
  ASSERT_TRUE(out);
  EXPECT_FALSE(SessionPrincipal(srv.GateState(), seen->session));
}

TEST(GateUnarmed, ASocketThatActsForItsCallerHasNobody) {
  App app;
  crow::request req;
  EXPECT_FALSE(UpgradeCallerOf(GateOf(app), req).has_value());
  EXPECT_FALSE(SessionPrincipal(GateOf(app), "anything").has_value());
}

TEST_F(Gate, AccountCreatedWhileRunningEndsSetupMode) {
  GatedServer srv(Users());
  auto c = srv.Client();
  auto before = c.Get("/data");
  ASSERT_TRUE(before);
  EXPECT_EQ(before->status, 503);
  AddUser("alice", Role::Admin);
  auto after = c.Get("/data");
  ASSERT_TRUE(after);
  EXPECT_EQ(after->status, 303);
}

TEST(GateUnarmed, PassesEverythingThrough) {
  App app;
  ServerConfig cfg;
  cfg.install_signals = false;
  ASSERT_TRUE(Configure(app, cfg).has_value());
  CROW_ROUTE(app, "/data")([] { return crow::response(200, "x"); });
  const auto port = static_cast<std::uint16_t>(TestPort() + 1);
  app.bindaddr("127.0.0.1").port(port);
  auto fut = app.run_async();
  app.wait_for_server_start();
  httplib::Client c("127.0.0.1", port);
  auto r = c.Get("/data");
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, 200);
  EXPECT_EQ(GateOf(app), nullptr);
  app.stop();
  fut.wait();
}

// ---- the first account, from the setup page ---------------------------

// A product's setup: one code, one use, the account written as the
// product would have its daemon write it.
struct FakeSetup {
  fs::path users;
  std::string code = "RIGHT-CODE";
  int asked = 0;
  auto Get() -> std::function<SetupResult(const SetupAsk &)> {
    return [this](const SetupAsk &ask) {
      ++asked;
      SetupResult r;
      if (ask.code != code) {
        r.wrong_code = true;
        r.error = "That is not this box's setup code.";
        return r;
      }
      std::vector<UserRecord> list;
      UpsertUser(list, {.name = ask.user,
                        .role = Role::Admin,
                        .hash = *HashPassword(ask.password, MinimumCost())});
      r.ok = WriteUsersFile(users.string(), list).has_value();
      code.clear();
      return r;
    };
  }
};

struct SetupFormState {
  std::string token;
  std::string cookie;
  int status = 0;
  std::string body;
};

auto LoadSetupForm(httplib::Client &c, const char *path = "/")
    -> SetupFormState {
  SetupFormState f;
  auto page = c.Get(path);
  if (!page) return f;
  f.status = page->status;
  f.body = page->body;
  const auto set = page->get_header_value("Set-Cookie");
  f.cookie = set.substr(0, set.find(';'));
  const std::string field = "name=\"csrf\" value=\"";
  const auto at = page->body.find(field);
  if (at == std::string::npos) return f;
  const auto from = at + field.size();
  f.token = page->body.substr(from, page->body.find('"', from) - from);
  return f;
}

auto PostSetup(httplib::Client &c, const SetupFormState &form,
               httplib::Params params) -> httplib::Result {
  params.emplace("csrf", form.token);
  return c.Post("/setup", httplib::Headers{{"Cookie", form.cookie}}, params);
}

TEST_F(Gate, WithoutASetupFunctionThePageHasNoFormAndTakesNoPost) {
  GatedServer s(Users());
  auto c = s.Client();
  const auto form = LoadSetupForm(c);
  EXPECT_EQ(form.status, 503);
  EXPECT_EQ(form.body.find("name=\"code\""), std::string::npos);
  auto r = c.Post("/setup", httplib::Params{{"code", "x"}, {"user", "ada"}});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->status, 503);
  EXPECT_FALSE(fs::exists(Users()));
}

TEST_F(Gate, TheSetupCodeMakesTheFirstAccountAndThePageIsGone) {
  FakeSetup setup{.users = Users()};
  GatedServer s(Users(), 3, setup.Get());
  auto c = s.Client();
  // Whatever is asked for, a box with no account answers with the
  // form, and with nothing of the product behind it.
  for (const char *path : {"/", "/data", "/login", "/setup"}) {
    const auto form = LoadSetupForm(c, path);
    EXPECT_EQ(form.status, 503) << path;
    EXPECT_NE(form.body.find("name=\"code\""), std::string::npos) << path;
    EXPECT_EQ(form.body.find("secret table"), std::string::npos) << path;
  }
  const auto form = LoadSetupForm(c);
  ASSERT_FALSE(form.token.empty());
  EXPECT_NE(form.cookie.find("_setup="), std::string::npos);
  auto made = PostSetup(c, form,
                        {{"code", "RIGHT-CODE"},
                         {"user", "ada"},
                         {"password", "a long password"},
                         {"password2", "a long password"}});
  ASSERT_TRUE(made);
  EXPECT_EQ(made->status, 303);
  EXPECT_EQ(made->get_header_value("Location"), "/login");
  // The account works, as an admin.
  const auto cookie = LogIn(c, "ada", "a long password");
  ASSERT_FALSE(cookie.empty());
  auto who = c.Get("/whoami", {{"Cookie", cookie}});
  ASSERT_TRUE(who);
  EXPECT_EQ(who->body, "ada:admin");
  // And the setup page is gone for good: the post is an ordinary
  // unauthenticated request now.
  auto again = PostSetup(c, form,
                         {{"code", "RIGHT-CODE"},
                          {"user", "eve"},
                          {"password", "another password"},
                          {"password2", "another password"}});
  ASSERT_TRUE(again);
  EXPECT_NE(again->status, 303);
  EXPECT_EQ(setup.asked, 1);
  EXPECT_EQ(LoadUsersFile(Users().string())->size(), 1U);
}

TEST_F(Gate, TheSetupFormRefusesBeforeTheProductIsAsked) {
  FakeSetup setup{.users = Users()};
  GatedServer s(Users(), 3, setup.Get());
  auto c = s.Client();
  const auto form = LoadSetupForm(c);
  auto post = [&](httplib::Params p) {
    auto r = PostSetup(c, form, std::move(p));
    return r ? r->status : 0;
  };
  // No token, a foreign token.
  auto bare = c.Post("/setup",
                     httplib::Params{{"code", "RIGHT-CODE"},
                                     {"user", "ada"},
                                     {"password", "a long password"},
                                     {"password2", "a long password"}});
  ASSERT_TRUE(bare);
  EXPECT_EQ(bare->status, 403);
  // A name that is none, a short password, two that differ.
  EXPECT_EQ(post({{"code", "RIGHT-CODE"}, {"user", "../x"},
                  {"password", "a long password"},
                  {"password2", "a long password"}}),
            400);
  EXPECT_EQ(post({{"code", "RIGHT-CODE"}, {"user", "ada"},
                  {"password", "short"}, {"password2", "short"}}),
            400);
  EXPECT_EQ(post({{"code", "RIGHT-CODE"}, {"user", "ada"},
                  {"password", "a long password"},
                  {"password2", "a wrong password"}}),
            400);
  EXPECT_EQ(setup.asked, 0);
  EXPECT_FALSE(fs::exists(Users()));
  // From another site.
  auto cross = c.Post("/setup",
                      httplib::Headers{{"Cookie", form.cookie},
                                       {"Origin", "https://evil.example"}},
                      httplib::Params{{"csrf", form.token},
                                      {"code", "RIGHT-CODE"},
                                      {"user", "ada"},
                                      {"password", "a long password"},
                                      {"password2", "a long password"}});
  ASSERT_TRUE(cross);
  EXPECT_EQ(cross->status, 403);
  EXPECT_EQ(setup.asked, 0);
}

TEST_F(Gate, WrongSetupCodesLockTheAddressOutEvenForTheRightOne) {
  FakeSetup setup{.users = Users()};
  GatedServer s(Users(), 3, setup.Get());
  auto c = s.Client();
  const auto form = LoadSetupForm(c);
  httplib::Params wrong = {{"code", "GUESS"}, {"user", "ada"},
                           {"password", "a long password"},
                           {"password2", "a long password"}};
  for (int i = 0; i < 3; ++i) {
    auto r = PostSetup(c, form, wrong);
    ASSERT_TRUE(r);
    EXPECT_EQ(r->status, 403);
    // The page never says how close a guess was, or repeats it.
    EXPECT_EQ(r->body.find("GUESS"), std::string::npos);
    EXPECT_EQ(r->body.find("RIGHT"), std::string::npos);
  }
  auto right = PostSetup(c, form,
                         {{"code", "RIGHT-CODE"}, {"user", "ada"},
                          {"password", "a long password"},
                          {"password2", "a long password"}});
  ASSERT_TRUE(right);
  EXPECT_EQ(right->status, 429);
  EXPECT_FALSE(right->get_header_value("Retry-After").empty());
  EXPECT_EQ(setup.asked, 3);
  EXPECT_FALSE(fs::exists(Users()));
}

TEST_F(Gate, HstsIsSentOnlyWhenTheProductSaysSo) {
  AddUser("alice", Role::Admin);
  {
    GatedServer s(Users());
    auto c = s.Client();
    auto r = c.Get("/login");
    ASSERT_TRUE(r);
    EXPECT_TRUE(r->get_header_value("Strict-Transport-Security").empty());
  }
  GatedServer s(Users(), 3, {}, true);
  auto c = s.Client();
  auto r = c.Get("/login");
  ASSERT_TRUE(r);
  EXPECT_EQ(r->get_header_value("Strict-Transport-Security"),
            "max-age=15552000");
}

}  // namespace
}  // namespace einheit::ui::auth
