/// @file form.h
/// @brief Form decoding for the login form and every later POST:
/// `application/x-www-form-urlencoded` and `multipart/form-data`.
///
/// Its own small decoder rather than Crow's `query_string`, so the
/// copies of a password that exist are ones this code owns and can
/// wipe.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_FORM_H_
#define INCLUDE_EINHEIT_UI_AUTH_FORM_H_

#include <cstddef>
#include <expected>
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

/// Why a request body was not decoded as a form.
enum class FormError {
  /// The Content-Type is neither urlencoded nor multipart/form-data.
  UnsupportedType,
  /// The body exceeds kMaxFormBytes.
  TooLarge,
  /// A multipart body without a boundary, or one that does not follow
  /// its own boundary.
  Malformed,
};

/// The boundary of a `multipart/form-data` Content-Type.
/// @param content_type The header value.
/// @returns The boundary, or empty when the type is not multipart or
///   names none.
auto MultipartBoundary(std::string_view content_type) -> std::string;

/// Decode a `multipart/form-data` body. Only fields are read: a part
/// with a `filename` is skipped. Later duplicates of a name are
/// ignored.
/// @param body Request body.
/// @param boundary Boundary from the Content-Type.
/// @returns Name/value pairs, or Malformed.
auto ParseMultipart(std::string_view body, std::string_view boundary)
    -> std::expected<std::unordered_map<std::string, std::string>,
                     FormError>;

/// Decode a form body by its Content-Type. An absent Content-Type is
/// read as urlencoded, which is what a client that names none sends.
/// @param content_type The Content-Type header (may be empty).
/// @param body Request body.
/// @returns Name/value pairs, or why the body is not a form.
auto ParseFormBody(std::string_view content_type, std::string_view body)
    -> std::expected<std::unordered_map<std::string, std::string>,
                     FormError>;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_FORM_H_
