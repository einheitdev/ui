/// @file test_partials.cc
/// @brief Render the framework's shared partials with realistic
/// contexts and assert the structural HTML they produce. Catches
/// breakage in partial templates without standing up an adapter.
// Copyright (c) 2026 Einheit Networks

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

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
        // Typed fields, on every console page.
        "/assets/console/widgets.js",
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

// A page with the console's meta and whatever else `console` holds.
auto ConsoleCtx(nlohmann::json console) -> nlohmann::json {
  return {{"meta",
           {{"title", "Drops"},
            {"active", "traffic.drops"},
            {"user", "ab"},
            {"role", "viewer"},
            {"csrf", "tok"},
            {"console", std::move(console)}}},
          {"data", nlohmann::json::object()}};
}

auto ReadAsset(const std::string &name) -> std::string {
  std::ifstream in(std::string(EINHEIT_UI_FRAMEWORK_ASSETS_DIR) + "/" +
                   name);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

TEST(ConsoleLayout, WithoutStoredPreferencesTheThemeIsTheBrowsersOwn) {
  auto eng = MakeFrameworkEngine();
  auto out = eng.Render("console", ConsoleCtx(ConsoleMeta()));
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("<html lang=\"en\" data-theme=\"dark\">"),
            std::string::npos);
  EXPECT_NE(out->find("localStorage.getItem('einheit:theme')"),
            std::string::npos);
  EXPECT_EQ(out->find("einheit-prefs"), std::string::npos);
  EXPECT_EQ(out->find("data-density"), std::string::npos);
  // No settings page, no link to one.
  EXPECT_EQ(out->find("c-menu-settings"), std::string::npos);
  EXPECT_EQ(out->find("c-menu-account"), std::string::npos);
}

TEST(ConsoleLayout, TheAccountMenuLeadsWithTheUsersOwnPage) {
  auto eng = MakeFrameworkEngine();
  auto console = ConsoleMeta();
  console["account"] = {{"href", "/account"}, {"label", "My \"account\""}};
  console["settings"] = {{"href", "/settings"}, {"label", "Settings"}};
  auto out = eng.Render("console", ConsoleCtx(console));
  ASSERT_TRUE(out.has_value()) << out.error().message;
  const auto account = out->find("href=\"/account\" id=\"c-menu-account\"");
  ASSERT_NE(account, std::string::npos);
  // A target of "Go to a page", its label an attribute, so escaped.
  EXPECT_NE(out->find("data-nav=\"My &quot;account&quot;\""),
            std::string::npos);
  // The user's own page, the product's settings, the theme, log out.
  const auto settings = out->find("id=\"c-menu-settings\"");
  const auto theme = out->find("data-theme-toggle");
  ASSERT_NE(settings, std::string::npos);
  ASSERT_NE(theme, std::string::npos);
  EXPECT_LT(account, settings);
  EXPECT_LT(settings, theme);
  // Without one, the settings link alone.
  console.erase("account");
  auto plain = eng.Render("console", ConsoleCtx(console));
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->find("c-menu-account"), std::string::npos);
  EXPECT_NE(plain->find("id=\"c-menu-settings\""), std::string::npos);
}

TEST(ConsoleLayout, AProductsOwnStylesheetsComeAfterTheConsoles) {
  auto eng = MakeFrameworkEngine();
  auto console = ConsoleMeta();
  console["styles"] = {"/brand/tools.css", "/brand/x\"y.css"};
  auto out = eng.Render("console", ConsoleCtx(console));
  ASSERT_TRUE(out.has_value()) << out.error().message;
  const auto own = out->find("<link rel=\"stylesheet\" "
                             "href=\"/brand/tools.css\">");
  ASSERT_NE(own, std::string::npos);
  EXPECT_LT(out->find("/assets/console/console.css"), own);
  // An attribute, so escaped.
  EXPECT_NE(out->find("href=\"/brand/x&quot;y.css\""), std::string::npos);
  // None named, none loaded.
  auto plain = eng.Render("console", ConsoleCtx(ConsoleMeta()));
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->find("/brand/"), std::string::npos);
}

TEST(ConsoleLayout, AProductsTopBarButtonsAndScripts) {
  auto eng = MakeFrameworkEngine();
  auto console = ConsoleMeta();
  console["tools"] = {{{"id", "c-term-button"},
                       {"icon", "code"},
                       {"label", "Terminal"},
                       {"key", "Ctrl `"},
                       {"data", {{"terminal-user", "ada\"><x"}}}}};
  console["scripts"] = {"/brand/terminal.js"};
  auto out = eng.Render("console", ConsoleCtx(console));
  ASSERT_TRUE(out.has_value()) << out.error().message;
  EXPECT_NE(out->find("id=\"c-term-button\" aria-label=\"Terminal\" "
                      "title=\"Terminal (Ctrl `)\""),
            std::string::npos);
  EXPECT_NE(out->find("icons.svg#code"), std::string::npos);
  // A value is an attribute's, so escaped.
  EXPECT_NE(out->find("data-terminal-user=\"ada&quot;&gt;&lt;x\""),
            std::string::npos);
  // Beside the account, before it.
  EXPECT_LT(out->find("c-term-button"), out->find("c-avatar"));
  EXPECT_NE(out->find("<script src=\"/brand/terminal.js\" defer>"),
            std::string::npos);
  auto plain = eng.Render("console", ConsoleCtx(ConsoleMeta()));
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->find("c-top-tool"), std::string::npos);
}

TEST(ConsoleLayout, AStoredThemeAndDensityAreOnTheFirstByteOfThePage) {
  auto eng = MakeFrameworkEngine();
  struct Case {
    const char *theme;
    const char *drawn;
  };
  for (const auto &c : {Case{"light", "light"}, Case{"dark", "dark"},
                        Case{"system", "dark"}}) {
    auto console = ConsoleMeta();
    console["prefs"] = {
        {"theme", c.theme},
        {"density", "compact"},
        {"json", "{\"theme\":\"x\",\"time\":{\"zone\":\"utc\"}}"}};
    console["settings"] = {{"href", "/settings"}, {"label", "Settings"}};
    auto out = eng.Render("console", ConsoleCtx(console));
    ASSERT_TRUE(out.has_value()) << out.error().message;
    // On <html>, by the server: nothing is repainted when a script
    // has run.
    const auto html = std::string("<html lang=\"en\" data-theme=\"") +
                      c.drawn + "\" data-theme-pref=\"" + c.theme +
                      "\" data-density=\"compact\">";
    EXPECT_NE(out->find(html), std::string::npos) << c.theme;
    // The attribute comes before the stylesheet and the script that
    // resolves "system" before any of the body.
    EXPECT_LT(out->find("matchMedia('(prefers-color-scheme: light)')"),
              out->find("/assets/console/console.css"));
    EXPECT_LT(out->find("matchMedia"), out->find("<body"));
    // The whole set, for scripts, as an attribute (so escaped).
    EXPECT_NE(out->find("<meta name=\"einheit-prefs\" content=\"{&quot;"
                        "theme&quot;:&quot;x&quot;"),
              std::string::npos);
    EXPECT_NE(out->find("href=\"/settings\" id=\"c-menu-settings\""),
              std::string::npos);
  }
}

TEST(ConsoleAssets, CompactChangesOnlyDensityTokens) {
  const auto css = ReadAsset("console/console.css");
  ASSERT_FALSE(css.empty());
  const auto at = css.find(":root[data-density=\"compact\"] {");
  ASSERT_NE(at, std::string::npos);
  const auto block = css.substr(at, css.find('}', at) - at);
  for (const char *token :
       {"--c-fs:", "--c-row-h:", "--c-pad:", "--c-ctl-h:", "--c-gap:"}) {
    EXPECT_NE(block.find(token), std::string::npos) << token;
  }
  // No colour, and a finger still needs what it needs.
  EXPECT_EQ(block.find('#'), std::string::npos);
  EXPECT_EQ(block.find("--c-touch"), std::string::npos);
}

TEST(ConsoleAssets, AButtonHasOneFaceWhateverElementItIs) {
  const auto css = ReadAsset("console/console.css");
  const auto at = css.find("\n.c-app .c-btn {");
  ASSERT_NE(at, std::string::npos);
  const auto block = css.substr(at, css.find('}', at) - at);
  // Above `.c-app button { font: inherit }`, which outranks `.c-btn`:
  // a <button> and a link of the class look the same.
  for (const char *want : {"font-family:", "font-size:", "font-weight: 600",
                           "line-height: normal"}) {
    EXPECT_NE(block.find(want), std::string::npos) << want;
  }
  // The content is centred, and the icon has the button's colour.
  EXPECT_NE(css.find("justify-content: center;\n  gap: 6px;"),
            std::string::npos);
  EXPECT_NE(css.find(".c-app .c-btn > .c-ic, .c-app .c-ibtn > .c-ic "
                     "{ color: inherit; }"),
            std::string::npos);
  // A container colours its own icon, not those of what it holds.
  EXPECT_NE(css.find(".c-panel-head > .c-ic {"), std::string::npos);
  EXPECT_EQ(css.find(".c-panel-head .c-ic {"), std::string::npos);
  EXPECT_EQ(css.find(".c-empty .c-ic {"), std::string::npos);
}

TEST(ConsoleAssets, AFieldsNameIsOneLineAndAFormPanelIsNotSqueezed) {
  const auto css = ReadAsset("console/console.css");
  const auto at = css.find(".c-fld > span:first-child {");
  ASSERT_NE(at, std::string::npos);
  const auto block = css.substr(at, css.find('}', at) - at);
  for (const char *want :
       {"white-space: nowrap", "text-overflow: ellipsis", "height: 18px"}) {
    EXPECT_NE(block.find(want), std::string::npos) << want;
  }
  EXPECT_NE(css.find(".c-fld-q {"), std::string::npos);
  EXPECT_NE(css.find(".c-col > .c-panel.c-panel-form { flex: none; }"),
            std::string::npos);
  // The setup and login cards: a label and its hint share one line.
  const auto label = css.find(".c-field label {");
  ASSERT_NE(label, std::string::npos);
  EXPECT_NE(css.substr(label, css.find('}', label) - label)
                .find("white-space: nowrap"),
            std::string::npos);
}

TEST(ConsoleAssets, AFileIsChosenWithTheConsolesOwnControl) {
  const auto css = ReadAsset("console/console.css");
  const auto js = ReadAsset("console/console.js");
  EXPECT_NE(css.find(".c-file {"), std::string::npos);
  EXPECT_NE(css.find(".c-file-name[data-empty=\"true\"] {"),
            std::string::npos);
  for (const char *want :
       {"[data-file-choose]", "[data-file-name]", "function initFiles()",
        "'drop'", "No file chosen"}) {
    EXPECT_NE(js.find(want), std::string::npos) << want;
  }
}

TEST(ConsoleAssets, EveryPaletteNamesEveryColourAndBothActionColours) {
  const auto css = ReadAsset("console/console.css");
  const auto block_of = [&](const std::string &head) {
    const auto at = css.find(head);
    EXPECT_NE(at, std::string::npos) << head;
    if (at == std::string::npos) return std::string();
    return css.substr(at, css.find("\n}", at) - at);
  };
  const auto dark = block_of(
      ":root, [data-palette=\"dark\"], [data-palette=\"contrast\"] {");
  const auto light =
      block_of(":root[data-theme=\"light\"], [data-palette=\"light\"] {");
  for (const char *token :
       {"--c-bg:", "--c-panel:", "--c-border:", "--c-text:", "--c-muted:",
        "--c-red:", "--c-red-text:", "--c-amber:", "--c-green:",
        "--c-blue:", "--c-sel:", "--c-hover:", "--c-solid-bg:",
        "--c-pending-bg:", "--c-shadow:",
        // An action's colour is said where the palette is, or a part
        // of the page in another palette would inherit the page's.
        "--c-act-allow:", "--c-act-drop:", "--c-act-reject:",
        "--c-act-other:", "--c-head:"}) {
    EXPECT_NE(dark.find(token), std::string::npos) << "dark " << token;
    EXPECT_NE(light.find(token), std::string::npos) << "light " << token;
  }
  EXPECT_NE(css.find("[data-palette=\"contrast\"] {\n  --c-bg: #000000;"),
            std::string::npos);
}

// The relative luminance of `#rrggbb`, by WCAG's formula.
auto Luminance(const std::string &hex) -> double {
  double sum = 0;
  const double weight[3] = {0.2126, 0.7152, 0.0722};
  for (int i = 0; i < 3; ++i) {
    const double c =
        std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16) / 255.0;
    sum += weight[i] *
           (c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
  }
  return sum;
}

TEST(ConsoleAssets, AColumnHeadingCanBeReadOnAPanelInEveryPalette) {
  const auto css = ReadAsset("console/console.css");
  const auto value_of = [](const std::string &block,
                           const std::string &token) {
    const auto at = block.find(token + ": #");
    EXPECT_NE(at, std::string::npos) << token;
    if (at == std::string::npos) return std::string("#000000");
    return block.substr(at + token.size() + 2, 7);
  };
  for (const char *head :
       {":root, [data-palette=\"dark\"], [data-palette=\"contrast\"] {",
        ":root[data-theme=\"light\"], [data-palette=\"light\"] {",
        "[data-palette=\"contrast\"] {\n  --c-bg: #000000;"}) {
    const auto at = css.find(head);
    ASSERT_NE(at, std::string::npos) << head;
    const auto block = css.substr(at, css.find("\n}", at) - at);
    const double fg = Luminance(value_of(block, "--c-head"));
    // A heading stands on a panel, and on the page where a table has
    // no panel of its own.
    for (const char *ground : {"--c-panel", "--c-panel2", "--c-bg"}) {
      const double bg = Luminance(value_of(block, ground));
      const double ratio =
          (std::max(fg, bg) + 0.05) / (std::min(fg, bg) + 0.05);
      EXPECT_GE(ratio, 4.5) << head << " on " << ground;
    }
  }
  // And the headings use it: none is drawn in the dimmer colour.
  for (const char *rule :
       {".c-table th {", ".c-legacy .data-table th {", ".c-rules th {"}) {
    const auto at = css.find(rule);
    ASSERT_NE(at, std::string::npos) << rule;
    const auto block = css.substr(at, css.find("\n}", at) - at);
    EXPECT_NE(block.find("color: var(--c-head);"), std::string::npos)
        << rule;
  }
}

TEST(ConsoleAssets, ARejectIsDrawnBesideADropAndNotAsOne) {
  const auto css = ReadAsset("console/console.css");
  // Its own colour in every palette, and never drop's.
  for (const char *line :
       {"  --c-act-reject: #ff9e64;", "  --c-act-reject: #ad4a12;",
        "  --c-act-reject: #ffb27d;",
        ".e-tok-reject { color: var(--c-act-reject); font-weight: 600; }",
        "[data-act=\"drop\"], [data-act=\"default\"] "
        "{ --c-act: var(--c-act-drop); }",
        ".c-code-line[data-mark=\"reject\"] {"}) {
    EXPECT_NE(css.find(line), std::string::npos) << line;
  }
  // And its own edge, which every row that shows an action draws.
  const auto at = css.find("[data-act=\"reject\"] {");
  ASSERT_NE(at, std::string::npos);
  const auto block = css.substr(at, css.find("\n}", at) - at);
  EXPECT_NE(block.find("--c-act: var(--c-act-reject);"), std::string::npos);
  EXPECT_NE(block.find("--c-act-edge: inset 2px 0 0 var(--c-act), "
                       "inset 4px 0 0 var(--c-panel),"),
            std::string::npos);
  EXPECT_EQ(css.find("box-shadow: inset 3px 0 0 var(--c-act);"),
            std::string::npos)
      << "an edge drawn without --c-act-edge shows a reject as a drop";
}

TEST(ConsoleAssets, TheScriptKeepsTheContractThePagesUse) {
  const auto js = ReadAsset("console/console.js");
  for (const char *want :
       {"meta[name=\"einheit-prefs\"]", "prefs: prefs, setPref: setPref",
        "formatTime: formatTime", "time[data-ts]", "console:choice",
        // A theme from before preferences were kept is carried over.
        "prefs.fresh && old === 'light'",
        "console:theme", "prefers-color-scheme: light"}) {
    EXPECT_NE(js.find(want), std::string::npos) << want;
  }
  // With stored preferences the browser's own store is left alone.
  EXPECT_LT(js.find("if (prefs) {"),
            js.find("localStorage.setItem('einheit:theme'"));
  // The bundle carries Vim keys for an editor that asks for them.
  const auto cm = ReadAsset("cm6/codemirror.js");
  EXPECT_NE(cm.find("vim"), std::string::npos);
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
