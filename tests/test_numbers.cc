/// @file test_numbers.cc
/// @brief The number formatter and reader against the vectors the
/// browser's twin (assets/console/numbers.js) is tested with, and the
/// per-request format a page is rendered in.
// Copyright (c) 2026 Einheit Networks

#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "einheit/ui/numbers.h"
#include "einheit/ui/render/template_engine.h"

namespace {

namespace n = einheit::ui::numbers;

auto ReadFile(const std::string &path) -> std::string {
  std::ifstream in(path);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

auto Vectors() -> nlohmann::json {
  const auto text = ReadFile(EINHEIT_UI_NUMBER_VECTORS);
  return nlohmann::json::parse(text);
}

auto FormatOf(const nlohmann::json &v) -> n::NumberFormat {
  n::NumberFormat f;
  if (!v.contains("fmt")) return f;
  const auto &j = v["fmt"];
  f.style = j.value("style", f.style);
  f.group = j.value("group", f.group);
  f.bytes = j.value("bytes", f.bytes);
  return f;
}

TEST(Numbers, EveryFormatVectorIsWrittenAsItSays) {
  const auto all = Vectors();
  ASSERT_GT(all["format"].size(), 50u);
  for (const auto &v : all["format"]) {
    const auto value = v["value"].get<std::string>();
    const auto kind = n::KindOf(v["kind"].get<std::string>());
    const auto f = FormatOf(v);
    EXPECT_EQ(n::Format(value, kind, f), v["out"].get<std::string>())
        << v.dump();
    if (v.contains("exact")) {
      EXPECT_EQ(n::Exact(value, kind, f), v["exact"].get<std::string>())
          << v.dump();
    }
  }
}

TEST(Numbers, EveryParseVectorIsReadAsItSays) {
  const auto all = Vectors();
  ASSERT_GT(all["parse"].size(), 50u);
  for (const auto &v : all["parse"]) {
    const auto got = n::Parse(v["typed"].get<std::string>(),
                              n::UnitsOf(v["units"].get<std::string>()),
                              FormatOf(v));
    if (v["out"].is_null()) {
      EXPECT_FALSE(got.has_value()) << v.dump() << " read as " << *got;
    } else {
      ASSERT_TRUE(got.has_value()) << v.dump();
      EXPECT_EQ(std::to_string(*got), v["out"].get<std::string>())
          << v.dump();
    }
  }
}

TEST(Numbers, ABrowsersFirstLanguageNamesItsSeparator) {
  for (const auto &v : Vectors()["languages"]) {
    EXPECT_EQ(n::GroupForLanguages(v["accept"].get<std::string>()),
              v["group"].get<std::string>())
        << v.dump();
  }
}

TEST(Numbers, AChoiceNamesASeparator) {
  EXPECT_EQ(n::GroupOf("dot", ","), ".");
  EXPECT_EQ(n::GroupOf("comma", "."), ",");
  EXPECT_EQ(n::GroupOf("space", ","), " ");
  EXPECT_EQ(n::GroupOf("none", ","), "");
  EXPECT_EQ(n::GroupOf("browser", "."), ".");
  EXPECT_EQ(n::DecimalMark({.group = "."}), ",");
  EXPECT_EQ(n::DecimalMark({.group = " "}), ".");
}

TEST(Numbers, TextIsWhatBothSidesRound) {
  EXPECT_EQ(n::Text(std::uint64_t{18446744073709551615ULL}),
            "18446744073709551615");
  EXPECT_EQ(n::Text(std::int64_t{-3}), "-3");
  EXPECT_EQ(n::Text(7.08333), "7.083");
  EXPECT_EQ(n::Text(12.0), "12");
  EXPECT_EQ(n::Text(-0.0001), "0");
  EXPECT_EQ(n::Text(1.0 / 0.0), "0");
}

TEST(Numbers, ARequestIsRenderedInItsReadersFormat) {
  // Outside a request: the default, which is how the console wrote
  // numbers before there was a choice.
  EXPECT_EQ(n::Current(), n::NumberFormat{});
  int asked = 0;
  n::SetProvider([&asked] {
    ++asked;
    n::NumberFormat f;
    f.style = "compact";
    f.group = n::GroupForLanguages(n::RequestLanguages());
    return f;
  });
  n::BeginRequest("de-DE,de;q=0.9");
  EXPECT_EQ(n::Current().group, ".");
  EXPECT_EQ(n::Current().style, "compact");
  // Asked once per request, however many numbers the page has.
  EXPECT_EQ(asked, 1);
  {
    n::ScopedFormat scoped({.style = "grouped", .group = ","});
    EXPECT_EQ(n::Current().style, "grouped");
  }
  EXPECT_EQ(n::Current().style, "compact");
  n::EndRequest();
  EXPECT_EQ(n::Current(), n::NumberFormat{});
  n::BeginRequest("en-US");
  EXPECT_EQ(n::Current().group, ",");
  EXPECT_EQ(asked, 2);
  // Another thread is not in this request.
  std::thread([] { EXPECT_EQ(n::Current(), n::NumberFormat{}); }).join();
  n::EndRequest();
  n::SetProvider({});
}

TEST(Numbers, ATemplateWritesNumbersInTheRequestsFormat) {
  einheit::ui::render::TemplateEngine eng({});
  const nlohmann::json ctx = {{"hits", 18691},
                              {"rate", 7.0833},
                              {"size", "12902400"}};
  const std::string tpl =
      "<span data-n=\"{{ numtext(hits) }}\">{{ num(hits) }}</span>"
      "|{{ num(rate, \"rate\") }}|{{ num(size, \"bytes\") }}"
      "|{{ numexact(hits) }}|{{ numtext(rate) }}";
  auto plain = eng.RenderString(tpl, ctx);
  ASSERT_TRUE(plain.has_value()) << plain.error().message;
  EXPECT_EQ(*plain,
            "<span data-n=\"18691\">18,691</span>|7.1/s|12.3 MiB|18,691"
            "|7.083");
  n::ScopedFormat scoped({.style = "compact", .group = "."});
  auto compact = eng.RenderString(tpl, ctx);
  ASSERT_TRUE(compact.has_value()) << compact.error().message;
  EXPECT_EQ(*compact,
            "<span data-n=\"18691\">18,7k</span>|7,1/s|12,3 MiB|18.691"
            "|7.083");
}

TEST(NumberAssets, ThePageHasTheFormatterBeforeWhatUsesIt) {
  const auto layout = ReadFile(std::string(EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR) +
                               "/console.html.inja");
  const auto numbers = layout.find("/assets/console/numbers.js");
  ASSERT_NE(numbers, std::string::npos);
  EXPECT_LT(numbers, layout.find("/assets/console/console.js"));
  EXPECT_LT(numbers, layout.find("/assets/console/widgets.js"));
  const auto dir = std::string(EINHEIT_UI_FRAMEWORK_ASSETS_DIR);
  const auto console = ReadFile(dir + "/console/console.js");
  for (const char *want :
       {"function renderNumbers(scope)", "doc.addEventListener('copy'",
        "num_style", "pointerdown", "j.n && j.n[k]"}) {
    EXPECT_NE(console.find(want), std::string::npos) << want;
  }
  const auto widgets = ReadFile(dir + "/console/widgets.js");
  for (const char *want :
       {"data-w-units", "'formdata'", "function numberField(input)"}) {
    EXPECT_NE(widgets.find(want), std::string::npos) << want;
  }
  // A table sorts a number by its value.
  EXPECT_NE(ReadFile(dir + "/console/select.js").find("num.dataset.n"),
            std::string::npos);
}

}  // namespace
