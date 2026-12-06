/// @file main.cc
/// @brief Top-level einheit-ui entry point. Parses argv, builds a
/// template engine pointed at the framework + adapter dirs, mounts
/// the selected adapter, and runs Crow.
// Copyright (c) 2026 Einheit Networks

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <CLI/CLI.hpp>
#include <crow.h>
#include <spdlog/spdlog.h>

#ifdef EINHEIT_UI_WITH_CONFD
#include "einheit/adapters/confd/ui_adapter.h"
#endif
#include "einheit/adapters/editor/ui_adapter.h"
#include "einheit/adapters/example/ui_adapter.h"
#include "einheit/adapters/hd_relay/ui_adapter.h"
#include "einheit/adapters/takt/ui_adapter.h"
#include "einheit/adapters/shell/ui_adapter.h"
#include "einheit/ui/adapter.h"
#include "einheit/ui/diff.h"
#include "einheit/ui/sparkline.h"
#include "einheit/ui/boundary.h"
#include "einheit/ui/render/template_engine.h"
#include "einheit/ui/route.h"
#include "einheit/ui/auth/routes.h"
#include "einheit/ui/server.h"
#include "einheit/ui/signals.h"
#include "einheit/ui/stream.h"
#include "einheit/ui/theme.h"

namespace {

/// Pick the first existing path from a candidate list. Falls back
/// to the last candidate (typically the cwd-relative default) even
/// if it doesn't exist so the caller still gets a useful error
/// from the eventual filesystem op.
auto FirstExisting(std::initializer_list<const char *> paths)
    -> std::string {
  const char *last = "";
  for (const char *p : paths) {
    if (!p || !*p) continue;
    last = p;
    if (std::filesystem::exists(p)) return p;
  }
  return last;
}

auto ResolveTemplatesDir(const std::string &override)
    -> std::string {
  if (!override.empty()) return override;
  return FirstExisting({
#ifdef EINHEIT_UI_TEMPLATES_DIR
      EINHEIT_UI_TEMPLATES_DIR,
#endif
#ifdef EINHEIT_UI_DEV_TEMPLATES_DIR
      EINHEIT_UI_DEV_TEMPLATES_DIR,
#endif
      "templates",
  });
}

auto ResolveAssetsDir(const std::string &override) -> std::string {
  if (!override.empty()) return override;
  return FirstExisting({
#ifdef EINHEIT_UI_INSTALLED_ASSETS_DIR
      EINHEIT_UI_INSTALLED_ASSETS_DIR,
#endif
#ifdef EINHEIT_UI_DEV_ASSETS_DIR
      EINHEIT_UI_DEV_ASSETS_DIR,
#endif
      "assets",
  });
}

}  // namespace

auto main(int argc, char **argv) -> int {
  CLI::App app{"einheit-ui — Einheit Networks web UI server"};
  std::string bind_addr = "127.0.0.1";
  std::uint16_t port = 7542;
  std::string tls_cert;
  std::string tls_key;
  bool insecure_http = false;
  std::string users_file;
  std::string adapter_name = "example";
  std::string templates_dir;
  std::string assets_dir;
  std::string theme_name = "psychotropic";
  std::string hd_url = "http://127.0.0.1:9090";
  std::string hd_token;
  std::string takt_url = "http://127.0.0.1:7433";

  // Editor adapter (CodeMirror 6 page). Off unless --editor.
  bool enable_editor = false;
  std::string editor_starter_text;
  std::string editor_starter_lang;

  // Shell adapter (web terminal). Off unless --shell is passed.
  bool enable_shell = false;
  std::string shell_launcher_path;
  std::string shell_cli_path;
  std::string shell_adapter = "example";
  std::string shell_role = "operator";
  std::string shell_user = "operator";
  std::uint32_t shell_uid = 0;
  std::uint32_t shell_gid = 0;
  std::string shell_target;
  std::string shell_endpoint;
  std::string shell_event_endpoint;
  bool shell_learn = false;

  app.add_option("--bind", bind_addr, "Bind address");
  app.add_option("--port", port, "TCP port");
  app.add_option("--tls-cert", tls_cert, "TLS certificate path");
  app.add_option("--tls-key", tls_key, "TLS private key path");
  app.add_flag("--insecure-http", insecure_http,
               "Serve plain HTTP on a non-loopback --bind anyway");
  app.add_option("--users-file", users_file,
                 "Require a login, against this account file "
                 "(name:role:argon2id-hash per line)");
  app.add_option("--adapter", adapter_name,
                 "Product adapter "
                 "(example | hd-relay | takt | confd)");
  app.add_option("--templates", templates_dir,
                 "Override templates root");
  app.add_option("--assets", assets_dir,
                 "Override assets directory");
  app.add_option("--theme", theme_name,
                 "Theme name (psychotropic, light, ocean, "
                 "forest, solarized-dark, high-contrast)");
  app.add_option("--hd-url", hd_url,
                 "Hyper-DERP daemon HTTP base URL "
                 "(hd-relay adapter only)");
  app.add_option("--hd-token", hd_token,
                 "Bearer token for the hd metrics endpoint "
                 "(optional)");
  app.add_option("--takt-url", takt_url,
                 "takt REST API base URL "
                 "(takt adapter only)");

  app.add_flag("--editor", enable_editor,
               "Mount the /edit CodeMirror 6 source editor "
               "alongside the primary adapter. The framework's "
               "scaffold is plain text; products ship their "
               "own grammar + analysis round-trip.");
  app.add_option("--editor-starter-text", editor_starter_text,
                 "Initial buffer contents shown on first load "
                 "of /edit (default empty)");
  app.add_option("--editor-starter-lang", editor_starter_lang,
                 "Language hint passed to the client-side editor "
                 "bootstrap (e.g. \"fwl\")");

  app.add_flag("--shell", enable_shell,
               "Mount the /shell web terminal alongside the "
               "primary adapter. Requires --shell-launcher and "
               "--shell-cli.");
  app.add_option("--shell-launcher", shell_launcher_path,
                 "Absolute path to einheit-shell-launcher");
  app.add_option("--shell-cli", shell_cli_path,
                 "Absolute path to the einheit cli binary");
  app.add_option("--shell-adapter", shell_adapter,
                 "Cli adapter for shell sessions (default 'example')");
  app.add_option("--shell-role", shell_role,
                 "Default role forwarded to cli (admin|operator|any)");
  app.add_option("--shell-user", shell_user,
                 "Operator name forwarded to cli (audit identity)");
  app.add_option("--shell-uid", shell_uid,
                 "Numeric uid the launcher drops to (0 = no drop)");
  app.add_option("--shell-gid", shell_gid,
                 "Numeric gid the launcher drops to");
  app.add_option("--shell-target", shell_target,
                 "Optional --target forwarded to cli");
  app.add_option("--shell-endpoint", shell_endpoint,
                 "Optional --endpoint forwarded to cli");
  app.add_option("--shell-event-endpoint", shell_event_endpoint,
                 "Optional --event-endpoint forwarded to cli");
  app.add_flag("--shell-learn", shell_learn,
               "Spawn cli sessions in --learn mode (in-process "
               "learning daemon — useful when no product daemon "
               "is listening, e.g. demos)");

  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError &e) {
    return app.exit(e);
  }

  std::unique_ptr<einheit::ui::ProductUiAdapter> adapter;
  if (adapter_name == "example") {
    adapter = einheit::adapters::example::NewExampleUiAdapter();
  } else if (adapter_name == "hd-relay") {
    einheit::adapters::hd_relay::HdClientConfig hcfg;
    hcfg.base_url = hd_url;
    hcfg.bearer_token = hd_token;
    adapter = einheit::adapters::hd_relay::NewHdRelayUiAdapter(
        std::move(hcfg));
  } else if (adapter_name == "takt") {
    einheit::adapters::takt::TaktClientConfig tcfg2;
    tcfg2.base_url = takt_url;
    adapter = einheit::adapters::takt::NewTaktUiAdapter(
        std::move(tcfg2));
  } else if (adapter_name == "confd") {
#ifdef EINHEIT_UI_WITH_CONFD
    // The reference "UI drives the CLI" appliance: mutations route
    // through the command engine, reads stay direct off the Runtime.
    adapter = einheit::adapters::confd::NewConfdUiAdapter();
#else
    std::cerr << "adapter 'confd' requires building with "
                 "EINHEIT_UI_WITH_ENGINE=ON\n";
    return 1;
#endif
  } else {
    std::cerr << std::format("unknown adapter '{}'\n",
                             adapter_name);
    return 1;
  }

  einheit::ui::render::TemplateEngineConfig tcfg;
  // Adapter dir first so it can shadow framework partials.
  tcfg.search_paths.push_back(adapter->TemplatesDir());
  // Shell adapter's templates dir (when enabled) sits next so its
  // shell/terminal partial resolves; falls back to framework if
  // not enabled.
  if (enable_shell) {
    tcfg.search_paths.push_back(
        einheit::adapters::shell::TemplatesDir());
  }
  if (enable_editor) {
    tcfg.search_paths.push_back(
        einheit::adapters::editor::TemplatesDir());
  }
  tcfg.search_paths.push_back(ResolveTemplatesDir(templates_dir));
#ifdef EINHEIT_UI_TEMPLATE_HOT_RELOAD
  tcfg.hot_reload = true;
#endif
  einheit::ui::render::TemplateEngine engine(std::move(tcfg));

  einheit::ui::App crow_app;
  einheit::ui::ServerConfig scfg;
  scfg.bind_addr = bind_addr;
  scfg.port = port;
  scfg.tls_cert_path = tls_cert;
  scfg.tls_key_path = tls_key;
  scfg.insecure_http = insecure_http;
  scfg.assets_dir = ResolveAssetsDir(assets_dir);
  if (auto r = einheit::ui::Configure(crow_app, scfg); !r) {
    std::cerr << std::format("server config: {}\n",
                             r.error().message);
    return 1;
  }

  // The reference binary serves unauthenticated unless given an
  // account file; a product binary arms the gate unconditionally.
  std::unique_ptr<einheit::ui::auth::Authenticator> authn;
  if (!users_file.empty()) {
    einheit::ui::auth::AuthenticatorConfig acfg;
    acfg.users_path = users_file;
    authn = std::make_unique<einheit::ui::auth::Authenticator>(acfg);
    einheit::ui::auth::GateConfig gcfg;
    gcfg.secure_cookie = !tls_cert.empty() && !tls_key.empty();
    gcfg.public_paths = {"/assets/base.css", "/theme.css"};
    gcfg.setup_command = "add a name:role:hash line to " + users_file;
    einheit::ui::auth::InstallAuth(crow_app, *authn, &engine, gcfg);
  } else {
    spdlog::warn("no --users-file: every page is served without a login");
  }

  einheit::ui::EventStream events(engine);
  events.Mount(crow_app);
  events.MountMetrics(crow_app);

  // Theme route — renders theme.css.inja with the palette the
  // request asks for. Precedence: ?name= query > einheit_theme
  // cookie > --theme flag default. Cache-Control is set to no-
  // store so a swap from sidebar.js takes effect on the next
  // request without intermediaries serving the previous palette.
  const auto default_theme = einheit::ui::NamedTheme(theme_name);
  CROW_ROUTE(crow_app, "/theme.css")
  ([&engine, default_theme](const crow::request &req) {
    auto pick_name = [&]() -> std::string {
      if (const auto *q = req.url_params.get("name"); q && *q) {
        return q;
      }
      const auto &cookie = req.get_header_value("Cookie");
      if (!cookie.empty()) {
        const std::string key = "einheit_theme=";
        auto pos = cookie.find(key);
        if (pos != std::string::npos) {
          auto start = pos + key.size();
          auto end = cookie.find(';', start);
          return cookie.substr(start,
                                end == std::string::npos
                                    ? std::string::npos
                                    : end - start);
        }
      }
      return {};
    };
    auto theme = default_theme;
    const auto requested = pick_name();
    if (!requested.empty()) {
      // NamedTheme falls back to DefaultDark on unknown names, so
      // we only override when the request actually matches a
      // known theme — otherwise an attacker-controlled cookie
      // could force the dark default and silently revert the
      // operator's choice.
      const auto known = einheit::ui::NamedThemeList();
      if (std::find(known.begin(), known.end(), requested) !=
          known.end()) {
        theme = einheit::ui::NamedTheme(requested);
      }
    }
    auto body = engine.Render("theme.css", einheit::ui::ToJson(theme));
    if (!body) {
      crow::response r{500, body.error().message};
      r.set_header("Content-Type", "text/plain; charset=utf-8");
      return r;
    }
    crow::response r{200, *body};
    r.set_header("Content-Type", "text/css; charset=utf-8");
    r.set_header("Cache-Control", "no-store");
    return r;
  });

  // Advanced settings page. Today the operator UI exposes its
  // preferences inline in the sidebar; /settings is the place
  // for things that don't belong in the rail (auth, network,
  // diagnostics dumps). Renders a placeholder so the link from
  // the rail isn't a 404.
  einheit::ui::SetLayoutSettingsPath("/settings");
  CROW_ROUTE(crow_app, "/settings")
  ([&engine](const crow::request &req) {
    einheit::ui::RenderArgs args;
    args.fragment = "settings";
    args.layout = "layout";
    args.data = nlohmann::json::object();
    args.meta = {{"title", "settings"}, {"active", "settings"}};
    auto r = einheit::ui::Render(engine, req, args);
    if (!r) {
      return einheit::ui::RenderError(engine, req, 500,
                                       "render_failed",
                                       r.error().message);
    }
    return std::move(*r);
  });

  // /widgets — manual gallery / kitchen sink. Demos every partial
  // in one place; doubles as a smoke-test surface and onboarding
  // reference for whoever writes the next adapter.
  CROW_ROUTE(crow_app, "/widgets")
  ([&engine](const crow::request &req) {
    auto example_diff = einheit::ui::Diff(
        "version: 1\nhostname: relay-old\nworkers: 4\n",
        "version: 2\nhostname: relay-01\nworkers: 8\n"
        "audit: enabled\n");
    // Pre-computed dasharrays for the rings: r=28, circumference
    // = 2*pi*28 ≈ 175.929. percent → filled length.
    constexpr double kCirc = 175.929;
    auto ring = [&](double pct) {
      return std::format("{:.2f} {:.2f}", kCirc * pct / 100.0,
                         kCirc);
    };
    const auto spark_a = einheit::ui::SparklinePoints(
        {3.0, 5.0, 4.0, 7.0, 6.0, 8.0, 9.0, 7.0, 8.0, 11.0});
    const auto spark_b = einheit::ui::SparklinePoints(
        {12.0, 11.0, 10.5, 11.5, 10.0, 9.5, 9.0, 8.0, 7.5, 7.0});
    nlohmann::json data;
    data["diff"] = einheit::ui::DiffToJson(example_diff);
    data["ring_cpu_dash"] = ring(72);
    data["ring_gpu_dash"] = ring(34);
    data["ring_net_dash"] = ring(89);
    // Tile + sub-partial configs. inja's `{% set tile = {...} %}`
    // can't embed variables in object literals, so each tile
    // lands here as a pre-built sub-object the template just
    // dereferences via `{% set tile = tile_throughput %}`.
    data["tile_throughput"] = {
        {"value", "12.4 MiB"},     {"label", "ingress / 1m"},
        {"delta_pct", 3.2},        {"semantic", "good"},
        {"sparkline_points", spark_a}};
    data["tile_peers"] = {
        {"value", "847"},          {"label", "active peers"},
        {"delta_pct", -1.4},       {"semantic", "info"},
        {"sparkline_points", spark_b}};
    data["tile_drops"] = {
        {"value", "3"},            {"label", "send drops"},
        {"delta_pct", 0},          {"semantic", "warn"},
        {"sparkline_points", ""}};
    data["tile_authfail"] = {
        {"value", "0"},            {"label", "auth failures"},
        {"delta_pct", 0},          {"semantic", "good"},
        {"sparkline_points", ""}};
    data["tabs_demo"] = {
        {"active", "overview"},
        {"entries",
         {{{"slug", "overview"}, {"label", "overview"}},
          {{"slug", "config"}, {"label", "config"}},
          {{"slug", "audit"}, {"label", "audit"}}}}};
    data["filter_demo"] = {
        {"target", "#widget-rows tr"},
        {"placeholder", "filter rows…"},
        {"counter_id", "widget-row-count"}};
    data["time_range_demo"] = {
        {"target", "#widget-noop"},
        {"url", "/widgets"},
        {"active", "1h"},
        {"options",
         {{{"slug", "1h"}, {"label", "1h"}},
          {{"slug", "6h"}, {"label", "6h"}},
          {{"slug", "24h"}, {"label", "24h"}},
          {{"slug", "7d"}, {"label", "7d"}}}}};
    for (const auto &name : {"alpha", "bravo", "charlie", "delta",
                              "echo"}) {
      data[std::format("copy_{}", name)] = {
          {"value", std::format("ck_{}", name)},
          {"label", "copy peer key"}};
    }
    einheit::ui::RenderArgs args;
    args.fragment = "widgets";
    args.layout = "layout";
    args.data = std::move(data);
    args.meta = {{"title", "widgets"}, {"active", "widgets"}};
    auto r = einheit::ui::Render(engine, req, args);
    if (!r) {
      return einheit::ui::RenderError(engine, req, 500,
                                       "render_failed",
                                       r.error().message);
    }
    return std::move(*r);
  });

  // /widgets/_toast — POST endpoint the gallery's "throw a toast"
  // buttons hit; publishes a toast over the event stream so we
  // can prove the server-driven path end to end.
  CROW_ROUTE(crow_app, "/widgets/_toast")
      .methods("POST"_method)([&events](const crow::request &req) {
        const auto *sev = req.url_params.get("severity");
        const auto *txt = req.url_params.get("text");
        events.PublishToast(sev ? sev : "info",
                            txt ? txt
                                : "the operator pressed the button");
        return crow::response(204);
      });

  // Stamp the framework's layout fallbacks once. Routes that
  // forget meta.nav / meta.brand fall back to these so the
  // sidebar always has the right entries — adapters only need
  // to set meta when they want to override.
  einheit::ui::SetLayoutPrimaryNav(
      einheit::ui::NavToJson(adapter->Nav()));
  einheit::ui::SetLayoutPrimaryBrand(adapter->DisplayName());

  einheit::ui::AdapterContext ctx{
      .app = &crow_app, .templates = &engine, .events = &events};
  adapter->Mount(ctx);

  if (enable_shell) {
    einheit::adapters::shell::ShellConfig scfg2;
    scfg2.launcher_path = shell_launcher_path;
    scfg2.cli_path = shell_cli_path;
    scfg2.cli_adapter = shell_adapter;
    scfg2.default_role = shell_role;
    scfg2.default_user = shell_user;
    scfg2.uid = shell_uid;
    scfg2.gid = shell_gid;
    scfg2.cli_target = shell_target;
    scfg2.cli_endpoint = shell_endpoint;
    scfg2.cli_event_endpoint = shell_event_endpoint;
    scfg2.cli_learn = shell_learn;
    scfg2.primary_nav = adapter->Nav();
    scfg2.primary_brand = adapter->DisplayName();
    if (auto r = einheit::adapters::shell::Mount(crow_app, engine,
                                                   scfg2);
        !r) {
      std::cerr << std::format("shell adapter: {}\n",
                               r.error().message);
      return 1;
    }
    // Tell the framework's layout where the shell lives so every
    // product page renders a "Shell" link in the sidebar foot.
    einheit::ui::SetLayoutShellPath("/shell");
  }

  if (enable_editor) {
    einheit::adapters::editor::EditorConfig ecfg;
    ecfg.starter_text = editor_starter_text;
    ecfg.starter_lang = editor_starter_lang;
    if (auto r = einheit::adapters::editor::Mount(crow_app, engine,
                                                    ecfg);
        !r) {
      std::cerr << std::format("editor adapter: {}\n",
                               r.error().message);
      return 1;
    }
    einheit::ui::SetLayoutEditorPath("/edit");
  }

  // Supervisor thread: consumes the async control-signal flags the
  // regime raises. SIGUSR2 -> dump status; SIGHUP -> flush/reopen
  // logs. The signal handlers themselves only flip a flag (all they
  // can safely do); the real work happens here on a normal thread.
  std::atomic<bool> supervisor_stop{false};
  std::thread supervisor([&] {
    using namespace std::chrono_literals;
    while (!supervisor_stop.load(std::memory_order_relaxed)) {
      einheit::ui::Guard("ui supervisor", [&] {
        if (einheit::ui::ConsumeStatusRequest()) {
          spdlog::info("[status] adapter={} subscribers={}",
                       adapter_name, events.SubscriberCount());
        }
        if (einheit::ui::ConsumeReloadRequest()) {
          spdlog::info("[reload] flushing logs");
          spdlog::default_logger()->flush();
        }
      });
      std::this_thread::sleep_for(200ms);
    }
  });

  // Last, after every route: a path nothing serves passes the gate
  // like any other, so only a logged-in caller is told it is a 404.
  if (authn) einheit::ui::auth::InstallNotFound(crow_app, &engine);

  const auto run_result = einheit::ui::Run(crow_app, scfg);
  supervisor_stop.store(true);
  supervisor.join();
  if (!run_result) {
    std::cerr << std::format("server: {}\n", run_result.error().message);
    return 1;
  }
  return 0;
}
