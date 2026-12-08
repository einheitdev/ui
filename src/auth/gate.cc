/// @file gate.cc
/// @brief The authentication middleware and the login routes.
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/gate.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <string>
#include <unordered_map>
#include <utility>

#include <nlohmann/json.hpp>
#include <sodium.h>
#include <spdlog/spdlog.h>

#include "einheit/ui/auth/form.h"
#include "einheit/ui/auth/routes.h"
#include "einheit/ui/numbers.h"
#include "einheit/ui/render/escape.h"
#include "einheit/ui/render/template_engine.h"
#include "einheit/ui/route.h"

namespace einheit::ui::auth {
namespace {

// A path no route registers. Pointing a refused WebSocket upgrade at
// it makes Crow's router answer "no such rule" instead of handing the
// socket to the route that was asked for.
constexpr const char *kDeniedUpgradePath = "/\x7f" "einheit-upgrade-denied";

thread_local std::optional<Principal> tl_principal;
thread_local std::string tl_csrf;

constexpr const char *kCsrfHeader = "X-CSRF-Token";
constexpr const char *kCsrfField = "csrf";

auto RandomHex(std::size_t bytes) -> std::string {
  std::string raw(bytes, '\0');
  randombytes_buf(raw.data(), raw.size());
  std::string hex(bytes * 2 + 1, '\0');
  sodium_bin2hex(hex.data(), hex.size(),
                 reinterpret_cast<const unsigned char *>(raw.data()),
                 raw.size());
  hex.resize(bytes * 2);
  return hex;
}

auto IsHexToken(std::string_view s) -> bool {
  if (s.size() != 64) return false;
  return std::all_of(s.begin(), s.end(), [](unsigned char c) {
    return std::isxdigit(c) != 0;
  });
}

auto Lower(std::string_view s) -> std::string {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return out;
}

auto IsSafeMethod(crow::HTTPMethod m) -> bool {
  return m == crow::HTTPMethod::Get || m == crow::HTTPMethod::Head;
}

auto IsPublic(const GateState &st, std::string_view path) -> bool {
  return std::find(st.cfg.public_paths.begin(), st.cfg.public_paths.end(),
                   path) != st.cfg.public_paths.end();
}

auto SetSecurityHeaders(crow::response &res) -> void {
  res.set_header("X-Frame-Options", "DENY");
  res.set_header("X-Content-Type-Options", "nosniff");
  res.set_header("Referrer-Policy", "same-origin");
}

auto WantsJson(const crow::request &req) -> bool {
  return DetectFormat(req) == ResponseFormat::Json;
}

// Render an auth page through the template engine, or as plain text
// when there is none (or the template is missing): a login page that
// cannot render must still never fall through to the data route.
auto AuthPage(const GateState &st, std::string_view name,
              nlohmann::json data, int status, std::string_view fallback)
    -> crow::response {
  data["product"] = st.cfg.product;
  if (st.cfg.page_extra) {
    const auto extra = st.cfg.page_extra();
    if (extra.is_object()) {
      for (const auto &[k, v] : extra.items()) {
        if (!data.contains(k)) data[k] = v;
      }
    }
  }
  if (st.templates != nullptr) {
    if (auto body = st.templates->Render(name, data)) {
      crow::response r{status, *body};
      r.set_header("Content-Type", "text/html; charset=utf-8");
      r.set_header("Cache-Control", "no-store");
      return r;
    } else {
      spdlog::warn("auth page '{}' did not render: {}", name,
                   body.error().message);
    }
  }
  crow::response r{status, std::string(fallback)};
  r.set_header("Content-Type", "text/plain; charset=utf-8");
  r.set_header("Cache-Control", "no-store");
  return r;
}

auto SetupPage(GateState &st, const crow::request &req) -> crow::response {
  const auto state = st.auth->State();
  const bool unreadable = state == DirectoryState::Unreadable;
  const std::string detail = unreadable ? st.auth->StateDetail() : "";
  if (WantsJson(req)) {
    nlohmann::json j = {
        {"code", unreadable ? "ui_users_unreadable" : "no_ui_users"},
        {"message", unreadable
                        ? "the account file cannot be read"
                        : "no web UI account exists yet"},
        {"hint", st.cfg.setup_command},
    };
    crow::response r{503, j.dump()};
    r.set_header("Content-Type", "application/json");
    return r;
  }
  const auto text = unreadable
      ? std::format("The account file cannot be read: {}\n", detail)
      : std::format(
            "No web UI account exists yet. Nothing is served until one "
            "does.\nCreate one on the box:\n\n  {}\n",
            st.cfg.setup_command);
  return AuthPage(st, "auth/setup",
                  {{"unreadable", unreadable},
                   {"detail", detail},
                   {"command", st.cfg.setup_command}},
                  503, text);
}

// The login page. It carries a CSRF token of its own: the same value
// in a cookie and in the form, which a page on another site can
// neither read nor set. The caller's cookie is kept when it has one,
// so a second tab does not invalidate the first tab's form.
//
// `kind` says which message `error` is, for a template that draws
// them differently: "credentials", "expired" (the form's token, or the
// session that was being used), "limited", or "" for none.
auto LoginPage(const GateState &st, const crow::request &req, int status,
               std::string_view error, std::string_view next,
               std::string_view user, std::string_view kind = "")
    -> crow::response {
  auto token = CookieValue(req.get_header_value("Cookie"),
                           LoginCsrfCookieName(st.cfg));
  const bool fresh = !IsHexToken(token);
  if (fresh) token = RandomHex(32);
  auto r = AuthPage(st, "auth/login",
                    {{"error", std::string(error)},
                     {"kind", std::string(kind)},
                     {"next", std::string(next)},
                     {"user", std::string(user)},
                     {"csrf", token}},
                    status,
                    error.empty() ? std::string("Log in at /login\n")
                                  : std::string(error) + "\n");
  if (fresh) r.add_header("Set-Cookie", LoginCsrfCookie(st.cfg, token));
  return r;
}

auto Redirect(std::string_view to) -> crow::response {
  crow::response r(303);
  r.set_header("Location", std::string(to));
  return r;
}

// What an unauthenticated request gets, in the shape it asked for.
auto Unauthenticated(const crow::request &req, bool had_session)
    -> crow::response {
  if (IsHxRequest(req)) {
    // HTMX follows HX-Redirect with a full navigation, so an expired
    // session on a boosted click lands on the login page rather than
    // swapping a login form into the middle of the dashboard.
    crow::response r(401);
    r.set_header("HX-Redirect", "/login");
    return r;
  }
  if (WantsJson(req)) {
    crow::response r{401, nlohmann::json{
                              {"code", "unauthenticated"},
                              {"message", "log in first"},
                              {"hint", "POST /login"},
                          }.dump()};
    r.set_header("Content-Type", "application/json");
    return r;
  }
  if (IsSafeMethod(req.method)) {
    return Redirect("/login?next=" +
                    render::EscapeUrl(SafeNext(req.raw_url)) +
                    (had_session ? "&expired=1" : ""));
  }
  crow::response r{401, "log in first\n"};
  r.set_header("Content-Type", "text/plain; charset=utf-8");
  return r;
}

auto Refuse(crow::response &res, crow::response with) -> void {
  res = std::move(with);
  SetSecurityHeaders(res);
  res.end();
}

auto DenyUpgrade(crow::request &req, std::string_view why) -> void {
  spdlog::info("websocket upgrade to {} from {} refused: {}", req.url,
               req.remote_ip_address, why);
  req.url = kDeniedUpgradePath;
}

auto PrincipalFor(GateState &st, const crow::request &req)
    -> std::optional<Principal> {
  const auto token = CookieValue(req.get_header_value("Cookie"),
                                 EffectiveCookieName(st.cfg));
  if (token.empty()) return std::nullopt;
  return st.auth->Authenticate(token);
}

// The CSRF token a request sent: the header HTMX and fetch() set, or
// the field a plain form carries.
auto SentCsrfToken(const crow::request &req) -> std::string {
  auto header = req.get_header_value(kCsrfHeader);
  if (!header.empty()) return header;
  auto form = ParseFormBody(req.get_header_value("Content-Type"), req.body);
  if (!form) return {};
  const auto it = form->find(kCsrfField);
  return it == form->end() ? std::string() : it->second;
}

auto HandleLoginPost(GateState &st, const crow::request &req)
    -> crow::response {
  auto parsed =
      ParseFormBody(req.get_header_value("Content-Type"), req.body);
  if (!parsed) {
    // Said plainly, instead of reading no fields out of a body in a
    // format this does not decode and answering "wrong password".
    const bool type = parsed.error() == FormError::UnsupportedType;
    crow::response r{
        type ? 415 : 400,
        type ? "send the login form as application/x-www-form-urlencoded "
               "or multipart/form-data\n"
             : "the login form could not be read\n"};
    r.set_header("Content-Type", "text/plain; charset=utf-8");
    return r;
  }
  auto &form = *parsed;
  auto user = form["user"];
  auto password = form["password"];
  const auto next = SafeNext(form["next"]);
  const auto csrf = form[kCsrfField];
  for (auto &[k, v] : form) Wipe(v);
  if (!TokensEqual(csrf, CookieValue(req.get_header_value("Cookie"),
                                     LoginCsrfCookieName(st.cfg)))) {
    Wipe(password);
    spdlog::warn("ui login from {} refused: no or wrong CSRF token",
                 req.remote_ip_address);
    return LoginPage(st, req, 403,
                     "This login form has expired. Try again.", next, "",
                     "expired");
  }

  const auto res = st.auth->Login(user, password, req.remote_ip_address);
  Wipe(password);
  const auto who = res.known_user ? std::format("user '{}'", user)
                                  : std::string("an unknown user");
  switch (res.status) {
    case LoginStatus::Ok: {
      spdlog::info("ui login: user '{}' from {}", user,
                   req.remote_ip_address);
      // Going nowhere in particular: the product may know where this
      // user starts.
      const auto to = next == "/" && st.cfg.landing
                          ? SafeNext(st.cfg.landing(user))
                          : next;
      auto r = Redirect(to);
      r.set_header("Set-Cookie", SessionCookie(st.cfg, res.token));
      r.set_header("Cache-Control", "no-store");
      return r;
    }
    case LoginStatus::RateLimited: {
      spdlog::warn("ui login from {} refused: rate limited for {}s",
                   req.remote_ip_address, res.retry_after.count());
      const auto minutes = (res.retry_after.count() + 59) / 60;
      auto r = LoginPage(
          st, req, 429,
          std::format("Too many failed logins from this address. Try "
                      "again in {} minute{}.",
                      minutes, minutes == 1 ? "" : "s"),
          next, "", "limited");
      r.set_header("Retry-After", std::to_string(res.retry_after.count()));
      return r;
    }
    case LoginStatus::NoUsers:
    case LoginStatus::Unavailable:
      return SetupPage(st, req);
    case LoginStatus::BadCredentials:
    default:
      spdlog::warn("ui login failed from {} for {}", req.remote_ip_address,
                   who);
      return LoginPage(st, req, 401, "Wrong user name or password.", next,
                       "", "credentials");
  }
}

// The setup form's own double-submit cookie. Not the login form's:
// that one is sent to /login only, and this form is served wherever
// a box with no account is asked for anything.
auto SetupCsrfCookieName(const GateConfig &cfg) -> std::string {
  return cfg.cookie_name + "_setup";
}

auto SetupCsrfCookie(const GateConfig &cfg, std::string_view token)
    -> std::string {
  return std::format("{}={}; Path=/; HttpOnly; SameSite=Strict{}",
                     SetupCsrfCookieName(cfg), token,
                     cfg.secure_cookie ? "; Secure" : "");
}

// The setup page with its form: a box with no account, and a product
// that makes the first one for whoever names its setup code. Carries
// the login form's own double-submit token.
auto SetupForm(GateState &st, const crow::request &req, int status,
               std::string_view error, std::string_view user)
    -> crow::response {
  auto token = CookieValue(req.get_header_value("Cookie"),
                           SetupCsrfCookieName(st.cfg));
  const bool fresh = !IsHexToken(token);
  if (fresh) token = RandomHex(32);
  auto r = AuthPage(st, "auth/setup",
                    {{"unreadable", false},
                     {"detail", ""},
                     {"form", true},
                     {"error", std::string(error)},
                     {"user", std::string(user)},
                     {"csrf", token},
                     {"min_password", kMinPasswordLength},
                     {"command", st.cfg.setup_command}},
                    status,
                    "No web UI account exists yet. Create the first one "
                    "at /setup with this box's setup code.\n");
  if (fresh) r.add_header("Set-Cookie", SetupCsrfCookie(st.cfg, token));
  return r;
}

auto HandleSetupPost(GateState &st, const crow::request &req)
    -> crow::response {
  auto parsed =
      ParseFormBody(req.get_header_value("Content-Type"), req.body);
  if (!parsed) {
    crow::response r{400, "the setup form could not be read\n"};
    r.set_header("Content-Type", "text/plain; charset=utf-8");
    return r;
  }
  auto &form = *parsed;
  SetupAsk ask;
  ask.code = form["code"];
  ask.user = form["user"];
  ask.password = form["password"];
  auto again = form["password2"];
  const auto csrf = form[kCsrfField];
  ask.remote = req.remote_ip_address;
  for (auto &[k, v] : form) Wipe(v);
  auto done = [&](crow::response r) {
    Wipe(ask.password);
    Wipe(again);
    Wipe(ask.code);
    return r;
  };
  if (!TokensEqual(csrf, CookieValue(req.get_header_value("Cookie"),
                                     SetupCsrfCookieName(st.cfg)))) {
    return done(SetupForm(st, req, 403,
                          "This form has expired. Try again.", ask.user));
  }
  // Wrong codes are counted per address, by the limiter that counts
  // wrong passwords.
  if (const auto wait = st.auth->SetupRetryAfter(ask.remote)) {
    const auto minutes = (wait->count() + 59) / 60;
    auto r = SetupForm(
        st, req, 429,
        std::format("Too many wrong setup codes from this address. Try "
                    "again in {} minute{}.",
                    minutes, minutes == 1 ? "" : "s"),
        ask.user);
    r.set_header("Retry-After", std::to_string(wait->count()));
    return done(std::move(r));
  }
  if (!ValidUserName(ask.user)) {
    return done(SetupForm(st, req, 400,
                          "A name is letters, digits, dots, dashes and "
                          "underscores, and starts with a letter.",
                          ""));
  }
  if (ask.password.size() < kMinPasswordLength ||
      ask.password.size() > kMaxPasswordLength) {
    return done(SetupForm(
        st, req, 400,
        std::format("A password is {} characters or more.",
                    kMinPasswordLength),
        ask.user));
  }
  if (ask.password != again) {
    return done(SetupForm(st, req, 400,
                          "The two passwords are not the same.", ask.user));
  }
  const auto res = st.cfg.setup(ask);
  if (!res.ok) {
    if (res.wrong_code) st.auth->RecordSetupFailure(ask.remote);
    spdlog::warn("ui setup from {} refused: {}", req.remote_ip_address,
                 res.wrong_code ? "wrong setup code" : res.error);
    return done(SetupForm(st, req, res.wrong_code ? 403 : 400,
                          res.error.empty() ? "The account was not made."
                                            : res.error,
                          ask.user));
  }
  spdlog::info("ui setup: first account '{}' made from {}", ask.user,
               req.remote_ip_address);
  st.auth->ReloadNow();
  return done(Redirect("/login"));
}

}  // namespace

void AuthGate::before_handle(crow::request &req, crow::response &res,
                             context &ctx) {
  ctx.principal.reset();
  tl_principal.reset();
  tl_csrf.clear();
  // What the page's numbers are written in is decided per request
  // (numbers::Current), from the caller's choices and languages.
  numbers::BeginRequest(req.get_header_value("Accept-Language"));
  if (!state) return;
  auto &st = *state;
  const std::string_view path = req.url;

  if (st.auth->State() != DirectoryState::Ready) {
    if (req.upgrade) return DenyUpgrade(req, "no accounts");
    if (IsPublic(st, path) && IsSafeMethod(req.method)) return;
    // A product that makes the first account from here, on a box that
    // has none (not one whose account file cannot be read): the form,
    // and its post. Everything else is still the page and nothing
    // more.
    if (st.cfg.setup && st.auth->State() == DirectoryState::NoUsers &&
        !WantsJson(req)) {
      if (req.method == crow::HTTPMethod::Post && path == "/setup") {
        if (!SameOrigin(req.get_header_value("Origin"),
                        req.get_header_value("Host"))) {
          return Refuse(res, crow::response(403, "cross-origin request\n"));
        }
        return Refuse(res, HandleSetupPost(st, req));
      }
      if (IsSafeMethod(req.method)) {
        return Refuse(res, SetupForm(st, req, 503, "", ""));
      }
    }
    return Refuse(res, SetupPage(st, req));
  }

  // Cross-site POSTs and sockets are refused whoever is asking. The
  // cookie is SameSite=Strict, so a browser would not send it anyway;
  // this also covers a login form posted from somewhere else.
  const auto origin = req.get_header_value("Origin");
  const auto host = req.get_header_value("Host");
  if ((req.upgrade || !IsSafeMethod(req.method)) &&
      !SameOrigin(origin, host)) {
    spdlog::warn("cross-origin {} {} from {} (Origin {}) refused",
                 crow::method_name(req.method), req.url,
                 req.remote_ip_address, origin);
    if (req.upgrade) return DenyUpgrade(req, "cross-origin");
    return Refuse(res, crow::response(403, "cross-origin request\n"));
  }

  if (auto p = PrincipalFor(st, req)) {
    const auto token = CsrfTokenFor(
        st, CookieValue(req.get_header_value("Cookie"),
                        EffectiveCookieName(st.cfg)));
    // A session's own request that changes something says so with the
    // session's token. The login form is the one exception: it checks
    // the token of its own cookie, session or none.
    if (!req.upgrade && !IsSafeMethod(req.method) && path != "/login" &&
        !TokensEqual(SentCsrfToken(req), token)) {
      spdlog::warn("{} {} from {} (user '{}') refused: no or wrong CSRF "
                   "token",
                   crow::method_name(req.method), req.url,
                   req.remote_ip_address, p->user);
      crow::response r{403, "missing or wrong CSRF token\n"};
      r.set_header("Content-Type", "text/plain; charset=utf-8");
      return Refuse(res, std::move(r));
    }
    ctx.principal = p;
    tl_principal = std::move(p);
    tl_csrf = token;
    return;
  }
  if (req.upgrade) return DenyUpgrade(req, "no session");
  if (path == "/login") return;
  if (IsPublic(st, path) && IsSafeMethod(req.method)) return;
  // A cookie that opens nothing is a session that ended (idle, the
  // account changed, the dashboard restarted), not a first visit.
  const bool had_session =
      !CookieValue(req.get_header_value("Cookie"),
                   EffectiveCookieName(st.cfg))
           .empty();
  Refuse(res, Unauthenticated(req, had_session));
}

void AuthGate::after_handle(crow::request & /*req*/, crow::response &res,
                            context &ctx) {
  numbers::EndRequest();
  if (!state) return;
  SetSecurityHeaders(res);
  if (state->cfg.hsts) {
    res.set_header("Strict-Transport-Security", "max-age=15552000");
  }
  // Anything an authenticated caller was shown is theirs alone; no
  // shared or browser cache keeps a copy past the session.
  if (ctx.principal && res.get_header_value("Cache-Control").empty()) {
    res.set_header("Cache-Control", "no-store");
  }
}

auto CurrentPrincipal() -> std::optional<Principal> { return tl_principal; }

auto CurrentCsrfToken() -> std::string { return tl_csrf; }

auto CsrfTokenFor(const GateState &state, std::string_view session_token)
    -> std::string {
  if (session_token.empty() || state.csrf_key.empty()) return {};
  unsigned char out[32];
  crypto_generichash(
      out, sizeof(out),
      reinterpret_cast<const unsigned char *>(session_token.data()),
      session_token.size(),
      reinterpret_cast<const unsigned char *>(state.csrf_key.data()),
      state.csrf_key.size());
  char hex[sizeof(out) * 2 + 1];
  sodium_bin2hex(hex, sizeof(hex), out, sizeof(out));
  return hex;
}

auto TokensEqual(std::string_view a, std::string_view b) -> bool {
  if (a.empty() || a.size() != b.size()) return false;
  return sodium_memcmp(a.data(), b.data(), a.size()) == 0;
}

auto LoginCsrfCookieName(const GateConfig &cfg) -> std::string {
  return cfg.cookie_name + "_csrf";
}

auto LoginCsrfCookie(const GateConfig &cfg, std::string_view token)
    -> std::string {
  return std::format("{}={}; Path=/login; HttpOnly; SameSite=Strict{}",
                     LoginCsrfCookieName(cfg), token,
                     cfg.secure_cookie ? "; Secure" : "");
}

auto CookieValue(std::string_view cookie_header, std::string_view name)
    -> std::string {
  while (!cookie_header.empty()) {
    const auto semi = cookie_header.find(';');
    auto pair = cookie_header.substr(0, semi);
    cookie_header = semi == std::string_view::npos
                        ? std::string_view{}
                        : cookie_header.substr(semi + 1);
    while (!pair.empty() && pair.front() == ' ') pair.remove_prefix(1);
    const auto eq = pair.find('=');
    if (eq == std::string_view::npos) continue;
    if (pair.substr(0, eq) != name) continue;
    auto value = pair.substr(eq + 1);
    while (!value.empty() && value.back() == ' ') value.remove_suffix(1);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    return std::string(value);
  }
  return {};
}

auto SafeNext(std::string_view next) -> std::string {
  if (next.empty() || next.size() > 2048 || next.front() != '/') return "/";
  if (next.size() > 1 && (next[1] == '/' || next[1] == '\\')) return "/";
  for (const char c : next) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7f || c == '\\') return "/";
  }
  // Never send someone straight back to the login form.
  if (next == "/login" || next.starts_with("/login?")) return "/";
  return std::string(next);
}

auto SameOrigin(std::string_view origin, std::string_view host) -> bool {
  if (origin.empty()) return true;
  if (host.empty()) return false;
  const auto scheme = origin.find("://");
  if (scheme == std::string_view::npos) return false;
  auto authority = origin.substr(scheme + 3);
  if (const auto slash = authority.find('/');
      slash != std::string_view::npos) {
    authority = authority.substr(0, slash);
  }
  return Lower(authority) == Lower(host);
}

auto EffectiveCookieName(const GateConfig &cfg) -> std::string {
  return cfg.secure_cookie ? "__Host-" + cfg.cookie_name : cfg.cookie_name;
}

auto SessionCookie(const GateConfig &cfg, std::string_view token)
    -> std::string {
  // No Max-Age: the browser forgets the cookie when it closes, and the
  // server's idle and absolute timeouts are what actually end it.
  return std::format("{}={}; Path=/; HttpOnly; SameSite=Strict{}",
                     EffectiveCookieName(cfg), token,
                     cfg.secure_cookie ? "; Secure" : "");
}

auto ClearedCookie(const GateConfig &cfg) -> std::string {
  return std::format("{}=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict{}",
                     EffectiveCookieName(cfg),
                     cfg.secure_cookie ? "; Secure" : "");
}

auto UpgradeAllowed(const std::shared_ptr<GateState> &state,
                    const crow::request &req) -> bool {
  if (!state) return true;
  if (state->auth->State() != DirectoryState::Ready) return false;
  if (!SameOrigin(req.get_header_value("Origin"),
                  req.get_header_value("Host"))) {
    return false;
  }
  return PrincipalFor(*state, req).has_value();
}

auto UpgradeCallerOf(const std::shared_ptr<GateState> &state,
                     const crow::request &req)
    -> std::optional<UpgradeCaller> {
  if (!state || !UpgradeAllowed(state, req)) return std::nullopt;
  const auto token = CookieValue(req.get_header_value("Cookie"),
                                 EffectiveCookieName(state->cfg));
  if (token.empty()) return std::nullopt;
  auto who = state->auth->Authenticate(token);
  if (!who) return std::nullopt;
  return UpgradeCaller{*who, token, CsrfTokenFor(*state, token)};
}

auto SessionPrincipal(const std::shared_ptr<GateState> &state,
                      std::string_view session) -> std::optional<Principal> {
  if (!state || session.empty() ||
      state->auth->State() != DirectoryState::Ready) {
    return std::nullopt;
  }
  return state->auth->Authenticate(session);
}

auto GateOf(App &app) -> std::shared_ptr<GateState> {
  return app.get_middleware<AuthGate>().state;
}

auto InstallAuth(App &app, Authenticator &auth,
                 const render::TemplateEngine *templates, GateConfig cfg)
    -> std::shared_ptr<GateState> {
  auto st = std::make_shared<GateState>();
  st->auth = &auth;
  st->templates = templates;
  st->cfg = std::move(cfg);
  st->csrf_key.assign(crypto_generichash_KEYBYTES, '\0');
  randombytes_buf(st->csrf_key.data(), st->csrf_key.size());
  app.get_middleware<AuthGate>().state = st;

  CROW_ROUTE(app, "/login")
      .methods(crow::HTTPMethod::Get, crow::HTTPMethod::Post)(
          [st](const crow::request &req) -> crow::response {
            if (req.method == crow::HTTPMethod::Post) {
              return HandleLoginPost(*st, req);
            }
            const auto *n = req.url_params.get("next");
            const auto next = SafeNext(n != nullptr ? n : "/");
            if (PrincipalFor(*st, req)) return Redirect(next);
            // Sent here with a session cookie that no longer opens
            // anything: say so, instead of a bare form that looks as
            // if the dashboard forgot who was there.
            if (req.url_params.get("expired") != nullptr) {
              return LoginPage(*st, req, 200,
                               "Your session ended. Log in again.", next,
                               "", "expired");
            }
            return LoginPage(*st, req, 200, "", next, "");
          });

  CROW_ROUTE(app, "/logout")
      .methods(crow::HTTPMethod::Post)(
          [st](const crow::request &req) -> crow::response {
            const auto token = CookieValue(req.get_header_value("Cookie"),
                                           EffectiveCookieName(st->cfg));
            if (auto p = CurrentPrincipal()) {
              spdlog::info("ui logout: user '{}' from {}", p->user,
                           req.remote_ip_address);
            }
            st->auth->Logout(token);
            auto r = Redirect("/login");
            r.set_header("Set-Cookie", ClearedCookie(st->cfg));
            return r;
          });
  return st;
}

auto InstallNotFound(App &app, const render::TemplateEngine *templates)
    -> void {
  // A rule, not Crow's catch-all: Crow answers a path no rule has
  // before any middleware runs, the gate included, and a rule is the
  // only thing it does not.
  app.route_dynamic("/<path>")
      // Not HEAD: Crow answers a HEAD from the GET rules when no HEAD
      // rule matches, and a HEAD rule here would match before them.
      .methods(crow::HTTPMethod::Get, crow::HTTPMethod::Post,
               crow::HTTPMethod::Put, crow::HTTPMethod::Patch,
               crow::HTTPMethod::Delete)(
          [templates](const crow::request &req,
                      std::string /*path*/) -> crow::response {
            if (templates != nullptr) {
              return RenderError(*templates, req, 404, "not_found",
                                 "There is no such page.");
            }
            crow::response r{404, "not found\n"};
            r.set_header("Content-Type", "text/plain; charset=utf-8");
            return r;
          });
}

}  // namespace einheit::ui::auth
