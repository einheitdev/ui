/// @file form.h
/// @brief `application/x-www-form-urlencoded` decoding for the login
/// form.
///
/// Its own small decoder rather than Crow's `query_string`, so the
/// copies of a password that exist are ones this code owns and can
/// wipe.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_FORM_H_
#define INCLUDE_EINHEIT_UI_AUTH_FORM_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

namespace einheit::ui::auth {

/// Largest form body decoded. A login form is a few hundred bytes;
/// anything past this is refused whole.
inline constexpr std::size_t kMaxFormBytes = 16 * 1024;

/// Decode a urlencoded body. `+` is a space and `%XX` a byte; a
/// malformed escape is kept literally. Later duplicates of a key are
/// ignored.
/// @param body Request body.
/// @returns Key/value pairs; empty when the body exceeds
///   kMaxFormBytes.
auto ParseForm(std::string_view body)
    -> std::unordered_map<std::string, std::string>;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_FORM_H_
