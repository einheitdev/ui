// Copyright (c) 2026 Einheit Networks
/// @file numbers.h
/// @brief How the console writes a number, and reads one typed into a
/// field: the server's side of `assets/console/numbers.js`.
///
/// One formatter for both sides. A page the server renders writes its
/// numbers the way the signed-in user chose (`Current()`), and the
/// browser writes the numbers it changes (a live table, a value pushed
/// over the socket, a field that is left) with the script's twin of
/// these functions. `tests/number_vectors.json` holds both to the same
/// output, as `tests/widget_vectors.json` does for the validators.
///
/// A number is handed over as decimal text ("18691", "-3", "7.083"),
/// never as a double, so that both sides round the same digits: half
/// away from zero, on the decimal value written.

#ifndef INCLUDE_EINHEIT_UI_NUMBERS_H_
#define INCLUDE_EINHEIT_UI_NUMBERS_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace einheit::ui::numbers {

/// How one person reads numbers.
struct NumberFormat {
  /// `grouped` (the whole value, thousands apart: 100,000) or
  /// `compact` (100.0k, 1.2M).
  std::string style = "grouped";
  /// The thousands separator itself: ",", ".", " " (a narrow
  /// space that does not break), "’" or "".
  std::string group = ",";
  /// `binary` (KiB, MiB) or `decimal` (kB, MB).
  std::string bytes = "binary";

  auto operator==(const NumberFormat &) const -> bool = default;
};

/// What a number counts, which decides its unit.
enum class Kind {
  /// Packets, hits, entries, flows: SI letters (k, M, G).
  kCount,
  /// A count per second: as a count, with "/s".
  kRate,
  /// A rate under a heading that says "/s" already: as a rate,
  /// without it.
  kPerSecond,
  /// Bytes: KiB or kB as the person chose, whatever the style.
  kBytes,
  /// Bits per second: kb/s, Mb/s, Gb/s, whatever the style.
  kBits,
};

/// The kind a word names: `count`, `rate`, `persec`, `bytes`,
/// `bits`. Anything else is a count.
auto KindOf(std::string_view word) -> Kind;

/// The decimal mark that goes with a separator: "," where the
/// thousands are apart by ".", else ".".
auto DecimalMark(const NumberFormat &f) -> std::string;

/// The separator a choice names: `dot`, `comma`, `space`, `none`, and
/// `browser`, which is `browser_group`.
auto GroupOf(std::string_view choice, std::string_view browser_group)
    -> std::string;

/// The separator the first language of an Accept-Language header
/// writes its numbers with (de: ".", en: ",", fr: a narrow space,
/// de-CH: "’"). "," for a language nobody listed.
auto GroupForLanguages(std::string_view accept_language) -> std::string;

/// A number as a person who chose `f` reads it. Text that is not a
/// decimal number is returned as it is.
/// @param value Decimal text: an optional "-", digits, and an optional
///   "." with digits.
auto Format(std::string_view value, Kind kind, const NumberFormat &f)
    -> std::string;

/// The whole value, grouped the way `f` groups: what a tip and a copy
/// give for a number shown short.
auto Exact(std::string_view value, Kind kind, const NumberFormat &f)
    -> std::string;

/// Decimal text for a number: digits for an integer, at most three
/// decimals for a double ("7.083"), "0" for what is not finite.
auto Text(std::uint64_t v) -> std::string;
auto Text(std::int64_t v) -> std::string;
auto Text(double v) -> std::string;

/// What a number field takes beside digits (`data-w-units`).
enum class Units {
  /// Digits and nothing else: a port, a VLAN id, an option number.
  kNone,
  /// The thousands apart (100,000, 100.000, 100 000).
  kGroup,
  /// That, a decimal mark, and k, M, G, T after it (1.5M).
  kSi,
  /// That, and KiB, MiB, kB, MB (64KiB); a bare k is the person's
  /// choice of binary or decimal.
  kBytes,
};

/// The units a word names: `group`, `si`, `bytes`; anything else is
/// none.
auto UnitsOf(std::string_view word) -> Units;

/// The whole number a person typed, or nullopt when it is none
/// (not a number, not whole once its letter is applied, or past
/// 2^63 - 1). Digits alone are always read; what else is read is
/// `units`. Where a "." or a "," could be either, `f` decides: a
/// separator followed by three digits is the person's thousands
/// separator when it is theirs, and a decimal mark otherwise; with no
/// letter after it, it can only be thousands.
auto Parse(std::string_view typed, Units units, const NumberFormat &f)
    -> std::optional<long long>;

/// The format of the request this thread is handling: what the
/// product's provider (`SetProvider`) says for it, asked once per
/// request, and the default format outside a request.
auto Current() -> NumberFormat;

/// Who says what a request's format is. Called on the request's
/// thread at most once per request; it may read `RequestLanguages()`
/// and the request's principal.
void SetProvider(std::function<NumberFormat()> provider);

/// Start a request on this thread (the auth gate calls it before every
/// route): forget the last request's format and keep what the browser
/// says its languages are.
/// @param accept_language The request's Accept-Language header.
void BeginRequest(std::string_view accept_language);

/// End the request on this thread: `Current()` is the default again.
void EndRequest();

/// The Accept-Language of the request this thread is handling.
auto RequestLanguages() -> std::string;

/// Use `f` on this thread while it lives (a test, a render for one
/// person outside a request).
class ScopedFormat {
 public:
  explicit ScopedFormat(NumberFormat f);
  ~ScopedFormat();
  ScopedFormat(const ScopedFormat &) = delete;
  auto operator=(const ScopedFormat &) -> ScopedFormat & = delete;

 private:
  std::optional<NumberFormat> was_;
};

}  // namespace einheit::ui::numbers

#endif  // INCLUDE_EINHEIT_UI_NUMBERS_H_
