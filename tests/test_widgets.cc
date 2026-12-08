/// @file test_widgets.cc
/// @brief The typed fields' validators against the vectors the
/// browser's validators are tested with (tests/widget_vectors.json).
// Copyright (c) 2026 Einheit Networks

#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "einheit/ui/render/template_engine.h"
#include "einheit/ui/widgets/gallery.h"
#include "einheit/ui/widgets/validate.h"

namespace {

using einheit::ui::widgets::FieldOptions;
using einheit::ui::widgets::KnownTypes;
using einheit::ui::widgets::Tidy;
using einheit::ui::widgets::Validate;

auto ReadFile(const std::string &path) -> std::string {
  std::ifstream in(path);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

auto OptionsOf(const nlohmann::json &v) -> FieldOptions {
  FieldOptions o;
  if (!v.contains("opts")) return o;
  const auto &j = v["opts"];
  o.list = j.value("list", "");
  if (j.contains("min")) o.min = j["min"].get<long long>();
  if (j.contains("max")) o.max = j["max"].get<long long>();
  if (j.contains("words")) {
    o.words = j["words"].get<std::vector<std::string>>();
  }
  o.msg = j.value("msg", "");
  o.required = j.value("required", false);
  o.units = j.value("units", "");
  o.number_format.group = j.value("group", ",");
  o.number_format.bytes = j.value("bytes", "binary");
  return o;
}

TEST(Widgets, EveryVectorIsTakenOrRefusedAsItSays) {
  const auto text = ReadFile(EINHEIT_UI_WIDGET_VECTORS);
  ASSERT_FALSE(text.empty()) << EINHEIT_UI_WIDGET_VECTORS;
  const auto vectors = nlohmann::json::parse(text);
  ASSERT_GT(vectors.size(), 100u);
  std::set<std::string> seen;
  for (const auto &v : vectors) {
    const auto type = v["type"].get<std::string>();
    const auto value = v["value"].get<std::string>();
    const auto opts = OptionsOf(v);
    const auto why = Validate(type, value, opts);
    seen.insert(type);
    EXPECT_EQ(why.empty(), v["ok"].get<bool>())
        << type << " " << value << ": " << why;
    if (v.contains("why")) {
      EXPECT_EQ(why, v["why"].get<std::string>()) << type << " " << value;
    }
    if (v.contains("tidy")) {
      EXPECT_EQ(Tidy(type, value, opts), v["tidy"].get<std::string>())
          << type << " " << value;
    }
  }
  // No type goes untested.
  for (const auto &type : KnownTypes()) {
    EXPECT_TRUE(seen.count(type)) << type << " has no vector";
  }
}

TEST(Widgets, TheBrowsersValidatorsNameTheSameTypes) {
  const auto js = ReadFile(std::string(EINHEIT_UI_FRAMEWORK_ASSETS_DIR) +
                           "/console/widgets.js");
  ASSERT_FALSE(js.empty());
  for (const auto &type : KnownTypes()) {
    const bool bare = js.find("\n    " + type + ": {") != std::string::npos;
    const bool quoted =
        js.find("\n    '" + type + "': {") != std::string::npos;
    EXPECT_TRUE(bare || quoted) << type << " is not a type of widgets.js";
  }
}

TEST(Widgets, ARefusalCanBeTheProductsOwnSentence) {
  FieldOptions o;
  o.msg = "a VLAN id is a number from 1 to 4094";
  o.min = 1;
  o.max = 4094;
  EXPECT_EQ(Validate("int", "5000", o), o.msg);
  EXPECT_EQ(Validate("int", "120", o), "");
}

TEST(Widgets, AListIsJudgedPieceByPieceAndAWordIsTaken) {
  FieldOptions o;
  o.list = "comma";
  o.words = {"any"};
  EXPECT_EQ(Validate("port-range", "any", o), "");
  EXPECT_EQ(Tidy("port-range", "80;443  8000-8010", o),
            "80, 443, 8000-8010");
  EXPECT_NE(Validate("port-range", "80, 70000", o), "");
}

TEST(WidgetGallery, ShowsEveryTypeInEveryState) {
  einheit::ui::render::TemplateEngineConfig cfg;
  cfg.search_paths = {EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR};
  einheit::ui::render::TemplateEngine eng(std::move(cfg));
  const auto data = einheit::ui::widgets::GalleryData();
  auto out = eng.Render("partials/widget_gallery", data);
  ASSERT_TRUE(out.has_value()) << out.error().message;
  std::set<std::string> shown;
  for (const auto &w : data["widgets"]) {
    const auto type = w["type"].get<std::string>();
    shown.insert(type);
    EXPECT_NE(out->find("data-widget=\"" + type + "\""), std::string::npos)
        << type;
    ASSERT_EQ(w["states"].size(), 6u) << type;
    // The value shown as taken is taken, and the one shown as refused
    // is refused: the gallery cannot show a state that is not one.
    FieldOptions o;
    o.list = w["list"].get<std::string>();
    if (!w["min"].get<std::string>().empty()) {
      o.min = std::stoll(w["min"].get<std::string>());
    }
    if (!w["max"].get<std::string>().empty()) {
      o.max = std::stoll(w["max"].get<std::string>());
    }
    o.units = w["units"].get<std::string>();
    o.required = w["secret"].get<bool>();
    EXPECT_EQ(Validate(type, w["states"][1]["value"].get<std::string>(), o),
              "")
        << type;
    EXPECT_NE(Validate(type, w["states"][3]["value"].get<std::string>(), o),
              "")
        << type;
  }
  for (const auto &type : KnownTypes()) {
    EXPECT_TRUE(shown.count(type)) << type << " is not in the gallery";
  }
  for (const char *want :
       {"data-state=\"empty\"", "data-state=\"filled\"",
        "data-state=\"focused\"", "data-state=\"invalid\"",
        "data-state=\"disabled\"", "data-state=\"read-only\"",
        " disabled>", " readonly>", "data-w-judge", "data-w-show=\"focus\"",
        "<textarea data-w=\"pem\"", "type=\"password\" data-w=\"secret\"",
        "data-w-list=\"comma\"", "data-w-min=\"1\" data-w-max=\"4094\"",
        "data-w-units=\"si\"", "data-w-units=\"bytes\"",
        "data-w-units=\"group\"",
        "class=\"c-file\" data-file"}) {
    EXPECT_NE(out->find(want), std::string::npos) << want;
  }
}

TEST(WidgetAssets, TheContractIsInTheScriptAndTheStylesheet) {
  const auto dir = std::string(EINHEIT_UI_FRAMEWORK_ASSETS_DIR);
  const auto js = ReadFile(dir + "/console/widgets.js");
  const auto css = ReadFile(dir + "/console/console.css");
  const auto console = ReadFile(dir + "/console/console.js");
  for (const char *want :
       {"aria-invalid", "aria-describedby", "'inputmode'", "'autocomplete'",
        "c-fld-err", "function check(scope)", "data-w-judge",
        "MutationObserver"}) {
    EXPECT_NE(js.find(want), std::string::npos) << want;
  }
  for (const char *want :
       {".c-fld-err {", ".c-fld input[aria-invalid=\"true\"]",
        ".c-fld input:disabled", ".c-fld-reveal {"}) {
    EXPECT_NE(css.find(want), std::string::npos) << want;
  }
  // A refused field holds the post back.
  EXPECT_NE(console.find("window.ConsoleWidgets.check(fields)"),
            std::string::npos);
}

}  // namespace
