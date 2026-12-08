/// @file numbers.cc
/// @brief The console's number formatter and reader. Every function
/// here has its twin in assets/console/numbers.js, in the same order;
/// tests/number_vectors.json holds both to the same output.
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/numbers.h"

#include <array>
#include <climits>
#include <cmath>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace einheit::ui::numbers {
namespace {

using U128 = unsigned __int128;

constexpr std::string_view kNarrowSpace = " ";
constexpr std::string_view kApostrophe = "’";

// A decimal number taken apart: its sign, and its magnitude as the
// integer `m` over 10^`frac_digits`.
struct Decimal {
  bool neg = false;
  U128 m = 0;
  int frac_digits = 0;
};

auto IsDigit(char c) -> bool { return c >= '0' && c <= '9'; }

auto Pow(U128 base, int n) -> U128 {
  U128 out = 1;
  for (int i = 0; i < n; ++i) out *= base;
  return out;
}

// At most 21 digits before the point and 9 after it: the products
// below stay inside 128 bits.
auto ParseDecimal(std::string_view s) -> std::optional<Decimal> {
  Decimal d;
  if (!s.empty() && s.front() == '-') {
    d.neg = true;
    s.remove_prefix(1);
  }
  const auto dot = s.find('.');
  const auto whole = s.substr(0, dot);
  const auto frac =
      dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
  if (whole.empty() || whole.size() > 21) return std::nullopt;
  if (dot != std::string_view::npos && (frac.empty() || frac.size() > 9)) {
    return std::nullopt;
  }
  for (const char c : whole) {
    if (!IsDigit(c)) return std::nullopt;
    d.m = d.m * 10 + static_cast<unsigned>(c - '0');
  }
  for (const char c : frac) {
    if (!IsDigit(c)) return std::nullopt;
    d.m = d.m * 10 + static_cast<unsigned>(c - '0');
  }
  d.frac_digits = static_cast<int>(frac.size());
  return d;
}

auto Digits(U128 n) -> std::string {
  if (n == 0) return "0";
  std::string out;
  while (n > 0) {
    out.insert(out.begin(), static_cast<char>('0' + static_cast<int>(n % 10)));
    n /= 10;
  }
  return out;
}

// n / d, rounded half away from zero (n is a magnitude).
auto RoundDiv(U128 n, U128 d) -> U128 { return (2 * n + d) / (2 * d); }

auto Grouped(const std::string &digits, std::string_view sep) -> std::string {
  std::string out;
  for (std::size_t i = 0; i < digits.size(); ++i) {
    if (i > 0 && (digits.size() - i) % 3 == 0) out += sep;
    out.push_back(digits[i]);
  }
  return out;
}

auto Sign(const Decimal &d, U128 shown) -> std::string {
  return d.neg && shown != 0 ? "-" : "";
}

// Tenths `t` written as "<whole><mark><tenth>".
auto Tenths(U128 t, std::string_view mark) -> std::string {
  return Digits(t / 10) + std::string(mark) +
         static_cast<char>('0' + static_cast<int>(t % 10));
}

constexpr std::array<std::string_view, 7> kSi = {"",  "k", "M", "G",
                                                 "T", "P", "E"};

// A magnitude of 1000 or more with one SI letter and one decimal: the
// letter is the smallest that keeps the rounded value under 1000.
auto Scaled(const Decimal &d, std::string_view mark) -> std::string {
  const U128 one = Pow(10, d.frac_digits);
  for (std::size_t k = 1; k < kSi.size(); ++k) {
    const U128 t = RoundDiv(d.m * 10, one * Pow(1000, static_cast<int>(k)));
    if (t < 10000 || k + 1 == kSi.size()) {
      return Sign(d, t) + Tenths(t, mark) + std::string(kSi[k]);
    }
  }
  return "";
}

auto FormatCount(const Decimal &d, const NumberFormat &f) -> std::string {
  const U128 whole = RoundDiv(d.m, Pow(10, d.frac_digits));
  if (f.style == "compact" && whole >= 1000) return Scaled(d, DecimalMark(f));
  return Sign(d, whole) + Grouped(Digits(whole), f.group);
}

auto FormatRate(const Decimal &d, const NumberFormat &f,
                std::string_view unit) -> std::string {
  const U128 one = Pow(10, d.frac_digits);
  if (d.m == 0) return "0" + std::string(unit);
  // Under ten a second, one decimal says whether it is one or nine.
  const U128 t = RoundDiv(d.m * 10, one);
  if (t < 100) {
    return Sign(d, t) + Tenths(t, DecimalMark(f)) + std::string(unit);
  }
  const U128 whole = RoundDiv(d.m, one);
  if (f.style == "compact" && whole >= 1000) {
    return Scaled(d, DecimalMark(f)) + std::string(unit);
  }
  return Sign(d, whole) + Grouped(Digits(whole), f.group) +
         std::string(unit);
}

constexpr std::array<std::string_view, 7> kBinary = {
    "B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
constexpr std::array<std::string_view, 7> kDecimalBytes = {
    "B", "kB", "MB", "GB", "TB", "PB", "EB"};

auto FormatBytes(const Decimal &d, const NumberFormat &f) -> std::string {
  const bool binary = f.bytes != "decimal";
  const U128 base = binary ? 1024 : 1000;
  const auto &units = binary ? kBinary : kDecimalBytes;
  const U128 one = Pow(10, d.frac_digits);
  const U128 whole = RoundDiv(d.m, one);
  if (whole < base) return Sign(d, whole) + Digits(whole) + " B";
  for (std::size_t k = 1; k < units.size(); ++k) {
    const U128 t = RoundDiv(d.m * 10, one * Pow(base, static_cast<int>(k)));
    if (t < base * 10 || k + 1 == units.size()) {
      return Sign(d, t) + Tenths(t, DecimalMark(f)) + " " +
             std::string(units[k]);
    }
  }
  return "";
}

constexpr std::array<std::string_view, 5> kBits = {"b/s", "kb/s", "Mb/s",
                                                   "Gb/s", "Tb/s"};

// As the console wrote a link's rate before there were preferences:
// one decimal under ten and from Gb/s up, none between.
auto FormatBits(const Decimal &d, const NumberFormat &f) -> std::string {
  const U128 one = Pow(10, d.frac_digits);
  const U128 whole = RoundDiv(d.m, one);
  if (whole < 1000) return Sign(d, whole) + Digits(whole) + " b/s";
  for (std::size_t k = 1; k < kBits.size(); ++k) {
    const U128 scale = one * Pow(1000, static_cast<int>(k));
    const U128 t = RoundDiv(d.m * 10, scale);
    const bool last = k + 1 == kBits.size();
    if (t >= 10000 && !last) continue;
    if (t < 100 || k >= 3) {
      return Sign(d, t) + Tenths(t, DecimalMark(f)) + " " +
             std::string(kBits[k]);
    }
    const U128 w = RoundDiv(d.m, scale);
    if (w >= 1000 && !last) continue;
    return Sign(d, w) + Digits(w) + " " + std::string(kBits[k]);
  }
  return "";
}

auto Lower(std::string_view s) -> std::string {
  std::string out(s);
  for (auto &c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

// One language's separator, by its tag ("de-ch") or its language
// ("de"), from CLDR's figures.
auto GroupOfTag(const std::string &tag) -> std::optional<std::string> {
  struct Entry {
    std::string_view tag;
    std::string_view group;
  };
  static constexpr std::array<Entry, 63> kTable = {{
      {"de-ch", kApostrophe}, {"de-li", kApostrophe},
      {"it-ch", kApostrophe}, {"de-at", kNarrowSpace},
      {"pt-pt", kNarrowSpace}, {"es-mx", ","}, {"es-us", ","},
      {"de", "."}, {"nl", "."}, {"da", "."}, {"it", "."}, {"es", "."},
      {"pt", "."}, {"id", "."}, {"tr", "."}, {"el", "."}, {"ro", "."},
      {"sl", "."}, {"hr", "."}, {"sr", "."}, {"bs", "."}, {"mk", "."},
      {"vi", "."}, {"is", "."}, {"ca", "."}, {"gl", "."}, {"eu", "."},
      {"fr", kNarrowSpace}, {"ru", kNarrowSpace}, {"uk", kNarrowSpace},
      {"pl", kNarrowSpace}, {"cs", kNarrowSpace}, {"sk", kNarrowSpace},
      {"sv", kNarrowSpace}, {"nb", kNarrowSpace}, {"nn", kNarrowSpace},
      {"no", kNarrowSpace}, {"fi", kNarrowSpace}, {"hu", kNarrowSpace},
      {"bg", kNarrowSpace}, {"et", kNarrowSpace}, {"lv", kNarrowSpace},
      {"lt", kNarrowSpace}, {"kk", kNarrowSpace}, {"be", kNarrowSpace},
      {"hy", kNarrowSpace}, {"ka", kNarrowSpace}, {"uz", kNarrowSpace},
      {"sq", kNarrowSpace}, {"en", ","}, {"ja", ","}, {"zh", ","},
      {"ko", ","}, {"he", ","}, {"th", ","}, {"hi", ","}, {"ms", ","},
      {"fil", ","}, {"ga", ","}, {"cy", ","}, {"mt", ","}, {"sw", ","},
      {"ar", ","},
  }};
  for (const auto &e : kTable) {
    if (e.tag == tag) return std::string(e.group);
  }
  return std::nullopt;
}

auto IsSpaceLike(std::string_view s, std::size_t at, std::size_t *len)
    -> bool {
  for (const std::string_view sp :
       {std::string_view(" "), std::string_view("_"), std::string_view("'"),
        kApostrophe, kNarrowSpace, std::string_view(" "),
        std::string_view(" ")}) {
    if (s.substr(at, sp.size()) == sp) {
      *len = sp.size();
      return true;
    }
  }
  return false;
}

// The white space a person or a paste leaves around a number: ASCII
// white space, and the no-break, narrow and thin spaces.
auto TrimSpaces(std::string_view s) -> std::string_view {
  constexpr std::array<std::string_view, 8> kWhite = {
      " ", "\t", "\n", "\r", " ", " ", " ", "\f"};
  bool cut = true;
  while (cut && !s.empty()) {
    cut = false;
    for (const auto w : kWhite) {
      if (s.starts_with(w)) {
        s.remove_prefix(w.size());
        cut = true;
      }
      if (s.ends_with(w)) {
        s.remove_suffix(w.size());
        cut = true;
      }
    }
  }
  return s;
}

// What a letter after the number multiplies it by; 0 for none.
auto Multiplier(const std::string &suffix, Units units,
                const NumberFormat &f) -> U128 {
  if (suffix.empty()) return 1;
  const bool binary = f.bytes != "decimal";
  const std::string_view letters = "kmgt";
  const auto si = [&](char c, U128 base) -> U128 {
    const auto at = letters.find(c);
    return at == std::string_view::npos ? 0
                                        : Pow(base, static_cast<int>(at) + 1);
  };
  if (units == Units::kSi) {
    return suffix.size() == 1 ? si(suffix[0], 1000) : 0;
  }
  if (units != Units::kBytes) return 0;
  if (suffix == "b") return 1;
  if (suffix.size() == 1) return si(suffix[0], binary ? 1024 : 1000);
  if (suffix.size() == 2 && suffix[1] == 'b') return si(suffix[0], 1000);
  if (suffix.size() == 3 && suffix[1] == 'i' && suffix[2] == 'b') {
    return si(suffix[0], 1024);
  }
  return 0;
}

struct ProviderBox {
  std::mutex mu;
  std::shared_ptr<std::function<NumberFormat()>> fn;
};

auto Provider() -> ProviderBox & {
  static ProviderBox box;
  return box;
}

struct RequestState {
  bool in_request = false;
  std::string languages;
  std::optional<NumberFormat> memo;
  std::optional<NumberFormat> scoped;
};

thread_local RequestState tl_state;

}  // namespace

auto KindOf(std::string_view word) -> Kind {
  if (word == "rate") return Kind::kRate;
  if (word == "persec") return Kind::kPerSecond;
  if (word == "bytes") return Kind::kBytes;
  if (word == "bits") return Kind::kBits;
  return Kind::kCount;
}

auto DecimalMark(const NumberFormat &f) -> std::string {
  return f.group == "." ? "," : ".";
}

auto GroupOf(std::string_view choice, std::string_view browser_group)
    -> std::string {
  if (choice == "dot") return ".";
  if (choice == "comma") return ",";
  if (choice == "space") return std::string(kNarrowSpace);
  if (choice == "none") return "";
  return std::string(browser_group);
}

auto GroupForLanguages(std::string_view accept_language) -> std::string {
  auto first = accept_language.substr(0, accept_language.find(','));
  first = first.substr(0, first.find(';'));
  auto tag = Lower(TrimSpaces(first));
  for (auto &c : tag) {
    if (c == '_') c = '-';
  }
  if (const auto g = GroupOfTag(tag)) return *g;
  // "de-DE" is German; "zh-Hant-TW" is Chinese.
  const auto language = tag.substr(0, tag.find('-'));
  if (const auto g = GroupOfTag(language)) return *g;
  return ",";
}

auto Format(std::string_view value, Kind kind, const NumberFormat &f)
    -> std::string {
  const auto d = ParseDecimal(value);
  if (!d) return std::string(value);
  switch (kind) {
    case Kind::kRate:
      return FormatRate(*d, f, "/s");
    case Kind::kPerSecond:
      return FormatRate(*d, f, "");
    case Kind::kBytes:
      return FormatBytes(*d, f);
    case Kind::kBits:
      return FormatBits(*d, f);
    case Kind::kCount:
      break;
  }
  return FormatCount(*d, f);
}

auto Exact(std::string_view value, Kind kind, const NumberFormat &f)
    -> std::string {
  const auto d = ParseDecimal(value);
  if (!d) return std::string(value);
  const U128 one = Pow(10, d->frac_digits);
  if (kind != Kind::kBytes && kind != Kind::kBits) {
    // At most two decimals, and none that are zero.
    const U128 h = RoundDiv(d->m * 100, one);
    std::string out = Sign(*d, h) + Grouped(Digits(h / 100), f.group);
    const int cents = static_cast<int>(h % 100);
    if (cents != 0) {
      out += DecimalMark(f);
      out.push_back(static_cast<char>('0' + cents / 10));
      if (cents % 10 != 0) out.push_back(static_cast<char>('0' + cents % 10));
    }
    return kind == Kind::kRate ? out + "/s" : out;
  }
  const U128 whole = RoundDiv(d->m, one);
  return Sign(*d, whole) + Grouped(Digits(whole), f.group) +
         (kind == Kind::kBytes ? " B" : " b/s");
}

auto Text(std::uint64_t v) -> std::string { return std::to_string(v); }

auto Text(std::int64_t v) -> std::string { return std::to_string(v); }

auto Text(double v) -> std::string {
  if (!std::isfinite(v)) return "0";
  auto s = std::format("{:.3f}", v);
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  if (s == "-0") return "0";
  return s;
}

auto UnitsOf(std::string_view word) -> Units {
  if (word == "group") return Units::kGroup;
  if (word == "si") return Units::kSi;
  if (word == "bytes") return Units::kBytes;
  return Units::kNone;
}

auto Parse(std::string_view typed, Units units, const NumberFormat &f)
    -> std::optional<long long> {
  auto s = TrimSpaces(typed);
  if (s.empty()) return std::nullopt;
  if (units == Units::kNone) {
    if (s.size() > 18) return std::nullopt;
    long long n = 0;
    for (const char c : s) {
      if (!IsDigit(c)) return std::nullopt;
      n = n * 10 + (c - '0');
    }
    return n;
  }

  // The letters at the end, and the spaces before them.
  std::size_t end = s.size();
  while (end > 0 && ((s[end - 1] >= 'a' && s[end - 1] <= 'z') ||
                     (s[end - 1] >= 'A' && s[end - 1] <= 'Z'))) {
    --end;
  }
  const auto suffix = Lower(s.substr(end));
  const U128 mult = Multiplier(suffix, units, f);
  if (mult == 0) return std::nullopt;
  auto number = TrimSpaces(s.substr(0, end));
  if (number.empty()) return std::nullopt;

  // Runs of digits and what stands between them: 'S' for a space, an
  // underscore or an apostrophe, else the character itself.
  std::vector<std::string> runs(1);
  std::vector<char> seps;
  for (std::size_t i = 0; i < number.size();) {
    std::size_t len = 0;
    if (IsDigit(number[i])) {
      runs.back().push_back(number[i]);
      ++i;
    } else if (number[i] == '.' || number[i] == ',') {
      seps.push_back(number[i]);
      runs.emplace_back();
      ++i;
    } else if (IsSpaceLike(number, i, &len)) {
      seps.push_back('S');
      runs.emplace_back();
      i += len;
    } else {
      return std::nullopt;
    }
  }
  for (const auto &r : runs) {
    if (r.empty()) return std::nullopt;
  }

  // Which separator, if any, is the decimal mark: only ever the last.
  int decimal_at = -1;
  const auto count = [&](char c) {
    int n = 0;
    for (const char x : seps) n += x == c ? 1 : 0;
    return n;
  };
  const int dots = count('.');
  const int commas = count(',');
  if (!seps.empty()) {
    const char last = seps.back();
    const int last_i = static_cast<int>(seps.size()) - 1;
    if (dots > 0 && commas > 0) {
      if (last == 'S' || count(last) != 1) return std::nullopt;
      decimal_at = last_i;
    } else if ((dots == 1 || commas == 1) && last != 'S' && !suffix.empty()) {
      const bool theirs = f.group == std::string(1, last);
      if (!(runs.back().size() == 3 && theirs)) decimal_at = last_i;
    }
  }
  if (decimal_at >= 0 && units == Units::kGroup) return std::nullopt;

  // The thousands: one kind of separator, and three digits after each.
  const std::size_t whole_runs =
      decimal_at >= 0 ? static_cast<std::size_t>(decimal_at) + 1
                      : runs.size();
  char grouping = 0;
  for (std::size_t i = 0; i + 1 < whole_runs; ++i) {
    if (grouping == 0) grouping = seps[i];
    if (seps[i] != grouping) return std::nullopt;
  }
  if (whole_runs > 1) {
    if (runs[0].size() > 3) return std::nullopt;
    for (std::size_t i = 1; i < whole_runs; ++i) {
      if (runs[i].size() != 3) return std::nullopt;
    }
  }
  std::string whole;
  for (std::size_t i = 0; i < whole_runs; ++i) whole += runs[i];
  const std::string frac = decimal_at >= 0 ? runs.back() : "";
  if (whole.size() > 21 || frac.size() > 9) return std::nullopt;

  U128 m = 0;
  for (const char c : whole + frac) {
    m = m * 10 + static_cast<unsigned>(c - '0');
  }
  const U128 one = Pow(10, static_cast<int>(frac.size()));
  const U128 scaled = m * mult;
  if (scaled % one != 0) return std::nullopt;
  const U128 v = scaled / one;
  if (v > static_cast<U128>(LLONG_MAX)) return std::nullopt;
  return static_cast<long long>(v);
}

auto Current() -> NumberFormat {
  auto &st = tl_state;
  if (st.scoped) return *st.scoped;
  if (!st.in_request) return {};
  if (st.memo) return *st.memo;
  std::shared_ptr<std::function<NumberFormat()>> fn;
  {
    auto &box = Provider();
    std::lock_guard<std::mutex> lk(box.mu);
    fn = box.fn;
  }
  st.memo = fn && *fn ? (*fn)() : NumberFormat{};
  return *st.memo;
}

void SetProvider(std::function<NumberFormat()> provider) {
  auto &box = Provider();
  std::lock_guard<std::mutex> lk(box.mu);
  box.fn = std::make_shared<std::function<NumberFormat()>>(
      std::move(provider));
}

void BeginRequest(std::string_view accept_language) {
  tl_state.in_request = true;
  tl_state.languages = std::string(accept_language);
  tl_state.memo.reset();
}

void EndRequest() {
  tl_state.in_request = false;
  tl_state.languages.clear();
  tl_state.memo.reset();
}

auto RequestLanguages() -> std::string { return tl_state.languages; }

ScopedFormat::ScopedFormat(NumberFormat f) : was_(tl_state.scoped) {
  tl_state.scoped = std::move(f);
}

ScopedFormat::~ScopedFormat() { tl_state.scoped = was_; }

}  // namespace einheit::ui::numbers
