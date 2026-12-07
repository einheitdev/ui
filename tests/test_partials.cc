/// @file test_partials.cc
/// @brief Render the framework's shared partials with realistic
/// contexts and assert the structural HTML they produce. Catches
/// breakage in partial templates without standing up an adapter.
// Copyright (c) 2026 Einheit Networks

#include <string>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "einheit/ui/render/template_engine.h"

namespace einheit::ui::render {
namespace {

auto MakeFrameworkEngine() -> TemplateEngine {
  TemplateEngineConfig cfg;
  cfg.search_paths = {EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR};
  return TemplateEngine(std::move(cfg));
}

// -- The console layout ------------------------------------------------

// What a product's layout-meta provider hands the console layout.
auto ConsoleMeta() -> nlohmann::json {
  return {
      {"product", "prod"},
      {"logo_dark", ""},
      {"logo_light", ""},
      {"favicon", ""},
      {"live_url", "/shell/live"},
      {"node", {{"name", "box-1"}, {"state", "good"}, {"title", "ok"}}},
      {"user", {{"initials", "AB"}}},
      {"pending", {{"on", false}, {"text", ""}}},
      {"sections",
       {{{"label", "Overview"}, {"slug", "overview"}, {"href", "/"},
         {"icon", "overview"}, {"key", "o"},
         {"items", nlohmann::json::array()}},
        {{"label", "Traffic"}, {"slug", "traffic"}, {"href", "/t"},
         {"icon", "traffic"}, {"key", "t"},
         {"items",
          {{{"label", "Drops"}, {"slug", "traffic.drops"},
            {"href", "/t/drops"}, {"live", "n_drops"},
            {"count", "3/s"}}}}}}},
      {"status",
       {{"left",
         {{{"key", "fd"}, {"text", "connected"}, {"state", "good"},
           {"dot", true}, {"optional", false}}}},
        {"right",
         {{{"key", "history"}, {"text", "1h in memory"},
           {"optional", true}}}}}},
  };
}

TEST(ConsoleLayout, RendersTheShellWithItsNavigationAndStatusBar) {
  auto eng = MakeFrameworkEngine();
  const nlohmann::json ctx = {
      {"meta",
       {{"title", "Drops"},
        {"active", "traffic.drops"},
        {"section", "traffic"},
        {"crumbs", {"box", "traffic", "drops"}},
        {"user", "ab"},
        {"role", "viewer"},
        {"csrf", "tok"},
        {"console", ConsoleMeta()}}},
      {"data", nlohmann::json::object()}};
  auto out = eng.Render("console", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  for (const char *want :
       {"<title>Drops \u00b7 box-1</title>", "class=\"c-logo-text\">prod<",
        "data-live-url=\"/shell/live\"", "data-nav=\"Overview\"",
        "data-nav=\"Traffic \u203a Drops\"", "data-live=\"n_drops\">3/s<",
        "data-key=\"t\"", "<!--EINHEIT_BODY-->", "data-live=\"fd\">connected<",
        "/assets/console/console.css", "/assets/console/console.js",
        // Pickers and long lists, on every console page.
        "/assets/console/select.js",
        "name=\"csrf\" value=\"tok\"", "data-theme-toggle", "data-clock",
        "data-live-show=\"pending\" hidden", ">AB<"}) {
    EXPECT_NE(out->find(want), std::string::npos) << want;
  }
  // The sub-item is the current page, its section the current section.
  EXPECT_NE(out->find("href=\"/t/drops\" data-nav=\"Traffic \u203a Drops\" "
                      "aria-current=\"page\""),
            std::string::npos);
  EXPECT_NE(out->find("title=\"Traffic (g t)\" aria-current=\"true\""),
            std::string::npos);
  // No HTMX and no socket unless a page asks for them.
  EXPECT_EQ(out->find("htmx"), std::string::npos);
  // No link to an icon nothing serves.
  EXPECT_EQ(out->find("rel=\"icon\""), std::string::npos);
}

TEST(ConsoleLayout, WrapsAClassicPageAndNeedsNeitherSectionNorCrumbs) {
  auto eng = MakeFrameworkEngine();
  // What RenderError's page has: a title and little else.
  const nlohmann::json ctx = {
      {"meta",
       {{"title", "error"},
        {"active", ""},
        {"user", ""},
        {"role", ""},
        {"csrf", ""},
        {"wrap", true},
        {"htmx", true},
        {"console", ConsoleMeta()}}},
      {"data", nlohmann::json::object()}};
  auto out = eng.Render("console", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("<span class=\"c-title\">error</span>"),
            std::string::npos);
  EXPECT_NE(out->find("c-content c-legacy"), std::string::npos);
  EXPECT_NE(out->find("ws-connect=\"/events\""), std::string::npos);
  EXPECT_NE(out->find("/assets/htmx.min.js"), std::string::npos);
  // Nobody is logged in: no logout form to post.
  EXPECT_EQ(out->find("action=\"/logout\""), std::string::npos);
}

TEST(ConsoleLayout, APendingChangeOffersItsActionsAndAPageItsScripts) {
  auto eng = MakeFrameworkEngine();
  auto console = ConsoleMeta();
  console["pending"] = {
      {"on", true},
      {"text", "ada's change reverts in 4:12"},
      {"href", "/changes/7"},
      {"actions",
       {{{"label", "Confirm"}, {"post", "/confirm"}, {"body", "{}"},
         {"solid", true}, {"confirm", ""}},
        {{"label", "Revert now"}, {"post", "/revert"},
         {"body", R"({"why": "x"})"}, {"solid", false},
         {"confirm", "Put it back?"},
         {"confirm_effect", "The previous one is loaded at once."},
         {"confirm_ok", "Revert now"},
         {"confirm_kind", "immediate"}}}}};
  const nlohmann::json ctx = {
      {"meta",
       {{"title", "t"}, {"active", ""}, {"user", "ab"}, {"role", "admin"},
        {"csrf", "tok"}, {"console", console},
        {"scripts", {"/brand/page.js"}}}},
      {"data", nlohmann::json::object()}};
  auto out = eng.Render("console", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  for (const char *want :
       {"change reverts in 4:12", "href=\"/changes/7\"",
        "data-post=\"/confirm\"", "c-btn-solid c-btn-amber",
        "data-post=\"/revert\"", "data-confirm=\"Put it back?\"",
        // What the console's own dialog says and how it is drawn.
        "data-confirm-effect=\"The previous one is loaded at once.\"",
        "data-confirm-ok=\"Revert now\"",
        "data-confirm-kind=\"immediate\"",
        // A body is JSON in an attribute: escaped there, decoded by
        // the browser, parsed by console.js.
        "data-body=\"{&quot;why&quot;: &quot;x&quot;}\"",
        "<script src=\"/brand/page.js\" defer></script>"}) {
    EXPECT_NE(out->find(want), std::string::npos) << want;
  }
  EXPECT_EQ(out->find("data-live-show=\"pending\" hidden"),
            std::string::npos);
  // The page's script comes after the layout's own, and select.js
  // after console.js, whose dialog and POST it leaves to it.
  EXPECT_LT(out->find("/assets/console/console.js"),
            out->find("/assets/console/select.js"));
  EXPECT_LT(out->find("/assets/console/select.js"),
            out->find("/brand/page.js"));
}

TEST(ClassicLayout, CarriesTheCsrfTokenForHtmxAndForLogout) {
  auto eng = MakeFrameworkEngine();
  const nlohmann::json ctx = {
      {"meta",
       {{"title", "t"}, {"brand", "b"}, {"active", ""},
        {"nav", nlohmann::json::array()}, {"shell", ""}, {"editor", ""},
        {"settings", ""}, {"user", "ab"}, {"role", "admin"},
        {"csrf", "tok42"}}},
      {"data", nlohmann::json::object()}};
  auto out = eng.Render("layout", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("name=\"csrf-token\" content=\"tok42\""),
            std::string::npos);
  EXPECT_NE(out->find("X-CSRF-Token"), std::string::npos);
  EXPECT_NE(out->find("name=\"csrf\" value=\"tok42\""), std::string::npos);
}

}  // namespace

TEST(PartialsCard, RendersTitleAndBody) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {
      {"title", "Status"},
      {"body", "uptime: 4d 12h"},
      {"semantic", "good"},
  };
  auto out = eng.Render("partials/card", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("Status"), std::string::npos);
  EXPECT_NE(out->find("uptime: 4d 12h"), std::string::npos);
  EXPECT_NE(out->find(R"(class="card card-good")"),
            std::string::npos);
}

TEST(PartialsTable, RendersHeadersAndCells) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {
      {"columns",
       nlohmann::json::array(
           {{{"header", "Peer"}, {"align", "left"}},
            {{"header", "State"}, {"align", "center"}}})},
      {"rows",
       nlohmann::json::array(
           {nlohmann::json::array(
               {{{"text", "munich"}},
                {{"text", "up"}, {"semantic", "good"}}})})},
  };
  auto out = eng.Render("partials/table", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("Peer"), std::string::npos);
  EXPECT_NE(out->find("State"), std::string::npos);
  EXPECT_NE(out->find("munich"), std::string::npos);
  EXPECT_NE(out->find("cell-good"), std::string::npos);
}

TEST(PartialsBadge, EmitsSemanticClass) {
  auto eng = MakeFrameworkEngine();
  auto out =
      eng.Render("partials/badge",
                 {{"text", "active"}, {"semantic", "good"}});
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("active"), std::string::npos);
  EXPECT_NE(out->find("badge-good"), std::string::npos);
}

TEST(PartialsBadge, DefaultsToInfoSemantic) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("partials/badge", {{"text", "x"}});
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("badge-info"), std::string::npos);
}

TEST(PartialsStatus, RendersLabelValuePairs) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {
      {"rows", nlohmann::json::array(
                   {{{"label", "hostname"}, {"value", "fw01"}},
                    {{"label", "uptime"},
                     {"value", "4d 12h"},
                     {"semantic", "good"}}})},
  };
  auto out = eng.Render("partials/status", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("hostname"), std::string::npos);
  EXPECT_NE(out->find("fw01"), std::string::npos);
  EXPECT_NE(out->find("uptime"), std::string::npos);
  EXPECT_NE(out->find("4d 12h"), std::string::npos);
  EXPECT_NE(out->find("cell-good"), std::string::npos);
}

TEST(PartialsButton, EmitsLabelAndDefaultPrimaryClass) {
  auto eng = MakeFrameworkEngine();
  // attrs must be an explicit empty object — `{{"attrs", {}}}`
  // initializer-list-collapses to JSON null, which inja can't
  // iterate.
  nlohmann::json ctx = {{"label", "Approve"}};
  ctx["attrs"] = nlohmann::json::object();
  auto out = eng.Render("partials/button", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("Approve"), std::string::npos);
  EXPECT_NE(out->find("btn-primary"), std::string::npos);
}

TEST(PartialsButton, ForwardsHtmxAttributes) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {
      {"label", "Deny"},
      {"semantic", "danger"},
      {"attrs",
       {{"hx-post", "/peers/abc/deny"},
        {"hx-confirm", "Sure?"}}},
  };
  auto out = eng.Render("partials/button", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("btn-danger"), std::string::npos);
  EXPECT_NE(out->find(R"(hx-post="/peers/abc/deny")"),
            std::string::npos);
  EXPECT_NE(out->find(R"(hx-confirm="Sure?")"), std::string::npos);
}

TEST(PartialsEmpty, UsesProvidedMessage) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("partials/empty",
                        {{"message", "no rules configured"}});
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("no rules configured"), std::string::npos);
}

TEST(PartialsEmpty, FallsBackToDefaultMessage) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("partials/empty", nlohmann::json::object());
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("nothing here yet"), std::string::npos);
}

TEST(PartialsLogEntry, RendersEntriesWithLowercasedLevelClass) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {
      {"entries",
       nlohmann::json::array(
           {{{"timestamp", "2026-04-25T10:30:00"},
             {"level", "INFO"},
             {"message", "engine started"}},
            {{"timestamp", "2026-04-25T10:30:05"},
             {"level", "ERROR"},
             {"message", "iface eth0 down"}}})},
  };
  auto out = eng.Render("partials/log_entry", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("engine started"), std::string::npos);
  EXPECT_NE(out->find("iface eth0 down"), std::string::npos);
  EXPECT_NE(out->find("log-info"), std::string::npos);
  EXPECT_NE(out->find("log-error"), std::string::npos);
}

TEST(PartialsLogEntry, FallsBackToEmptyMessageOnNoEntries) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("partials/log_entry",
                        {{"entries", nlohmann::json::array()}});
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("no log entries yet"), std::string::npos);
}

TEST(PartialsError, RendersCodeMessageHint) {
  auto eng = MakeFrameworkEngine();
  nlohmann::json ctx = {{"code", "render_failed"},
                        {"message", "template missing"},
                        {"hint", "check the path"}};
  auto out = eng.Render("partials/error", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("render_failed"), std::string::npos);
  EXPECT_NE(out->find("template missing"), std::string::npos);
  EXPECT_NE(out->find("check the path"), std::string::npos);
}


// II-B4: on every f page the sidebar's Edit and Shell links were
// href="" and Advanced settings went to a /settings nothing serves.
// The route injects "" for an unmounted editor/shell, and inja treats
// "" as true, so `{% if meta.editor %}` drew the link anyway.
auto SidebarMeta() -> nlohmann::json {
  return {{"meta",
           {{"active", ""},
            {"brand", "f"},
            {"nav", nlohmann::json::array()},
            {"user", ""},
            {"role", ""},
            {"shell", ""},
            {"editor", ""},
            {"settings", ""}}}};
}

TEST(PartialsSidebar, AnUnmountedModuleDrawsNoLink) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("partials/sidebar", SidebarMeta());
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_EQ(out->find(R"(href="")"), std::string::npos) << *out;
  EXPECT_EQ(out->find("Advanced settings"), std::string::npos) << *out;
  EXPECT_EQ(out->find(">Shell<"), std::string::npos) << *out;
  EXPECT_EQ(out->find(">Edit<"), std::string::npos) << *out;
}

TEST(PartialsSidebar, AMountedModuleDrawsItsLink) {
  auto eng = MakeFrameworkEngine();
  auto ctx = SidebarMeta();
  ctx["meta"]["shell"] = "/shell";
  ctx["meta"]["editor"] = "/edit";
  ctx["meta"]["settings"] = "/settings";
  auto out = eng.Render("partials/sidebar", ctx);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find(R"(href="/shell")"), std::string::npos);
  EXPECT_NE(out->find(R"(href="/edit")"), std::string::npos);
  EXPECT_NE(out->find(R"(href="/settings")"), std::string::npos);
}
}  // namespace einheit::ui::render
