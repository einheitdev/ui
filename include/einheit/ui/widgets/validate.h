/// @file validate.h
/// @brief What the console's typed fields take: the server's side of
/// `assets/console/widgets.js`. A product validates a posted value
/// with the function the page validated it with, so the refusal a
/// person reads where they type is the refusal the server gives.
/// `tests/widget_vectors.json` is tested against both.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_WIDGETS_VALIDATE_H_
#define INCLUDE_EINHEIT_UI_WIDGETS_VALIDATE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "einheit/ui/numbers.h"

namespace einheit::ui::widgets {

/// What a field says about itself beside its type: the `data-w-*`
/// attributes of the markup contract.
struct FieldOptions {
  /// "" for one value; "space" or "comma" for several, joined so.
  std::string list;
  /// Lower bound of a number (`int`). Default 0.
  std::optional<long long> min;
  /// Upper bound of a number (`int`). Default 4294967295.
  std::optional<long long> max;
  /// Words the field takes beside its type ("any").
  std::vector<std::string> words;
  /// The refusal to give in place of the type's own; a `{}` in it is
  /// the refused value (one piece of a list).
  std::string msg;
  /// Whether an empty field is refused.
  bool required = false;
  /// What a number (`int`) takes beside digits (`data-w-units`): ""
  /// (nothing: a VLAN id, an option number), "group" (the thousands
  /// apart), "si" (and 1.5k, 2M), "bytes" (and 64KiB, 64kB). Such a
  /// field is tidied to the plain integer it reads as.
  std::string units;
  /// How the person who types reads numbers: their thousands
  /// separator decides a "." or "," that could be either, and their
  /// choice of bytes what a bare k is in a byte field.
  numbers::NumberFormat number_format;
};

/// The types a field can have (`data-w`), in the order of widgets.js.
/// @returns Their names.
auto KnownTypes() -> std::vector<std::string>;

/// What a field holds once it is left: trimmed, lower-cased where the
/// type's case carries nothing, a MAC in colons, a list's separators
/// made one.
/// @param type The field's type; an unknown one returns `value`.
/// @param value What was typed or pasted.
/// @param opts The field's options.
/// @returns The tidied value.
auto Tidy(std::string_view type, std::string_view value,
          const FieldOptions &opts = {}) -> std::string;

/// Whether a field's value is one its type takes.
/// @param type The field's type; an unknown one takes everything.
/// @param value What was typed or pasted; it is tidied first.
/// @param opts The field's options.
/// @returns "" when it is taken, else the sentence that refuses it.
auto Validate(std::string_view type, std::string_view value,
              const FieldOptions &opts = {}) -> std::string;

}  // namespace einheit::ui::widgets

#endif  // INCLUDE_EINHEIT_UI_WIDGETS_VALIDATE_H_
