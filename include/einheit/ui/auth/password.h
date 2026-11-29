/// @file password.h
/// @brief Slow salted password hashing for UI accounts.
///
/// argon2id through libsodium's `crypto_pwhash_str`, which writes the
/// salt and the cost parameters into the encoded string, so a stored
/// hash verifies under whatever parameters it was made with and a
/// later cost increase needs no migration. Verification is
/// `crypto_pwhash_str_verify`, which compares in constant time.
///
/// Crow-free on purpose: a product's CLI links this to create the
/// accounts the web UI later checks, and must not pull in an HTTP
/// server to do so.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_PASSWORD_H_
#define INCLUDE_EINHEIT_UI_AUTH_PASSWORD_H_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "einheit/ui/error.h"

namespace einheit::ui::auth {

/// Errors raised by password hashing.
enum class PasswordError {
  /// libsodium could not be initialised.
  CryptoInit,
  /// The password is outside the accepted length range.
  BadLength,
  /// The hash function failed (usually: not enough memory).
  HashFailed,
};

/// argon2id cost. The defaults are libsodium's INTERACTIVE limits
/// (2 passes, 64 MiB), which is its recommendation for an online
/// login. Tests lower them to keep the suite fast.
struct HashCost {
  /// Number of passes.
  std::uint64_t ops = 2;
  /// Memory in bytes.
  std::size_t mem = 64u * 1024u * 1024u;
};

/// The cheapest cost libsodium accepts. For tests only.
/// @returns A HashCost at crypto_pwhash's minimum limits.
auto MinimumCost() -> HashCost;

/// Shortest password HashPassword accepts.
inline constexpr std::size_t kMinPasswordLength = 10;
/// Longest password HashPassword accepts. Bounds the work an
/// unauthenticated login POST can ask for.
inline constexpr std::size_t kMaxPasswordLength = 1024;

/// Initialise libsodium once. Safe to call from any thread, any
/// number of times.
/// @returns true when the library is usable.
auto EnsureCryptoInit() -> bool;

/// Hash a password with a fresh random salt.
/// @param password The password. Never logged.
/// @param cost argon2id cost parameters.
/// @returns The encoded `$argon2id$...` string, or PasswordError.
auto HashPassword(std::string_view password,
                  const HashCost &cost = HashCost{})
    -> std::expected<std::string, Error<PasswordError>>;

/// Check a password against an encoded hash, in constant time with
/// respect to the password. A malformed or empty hash never matches.
/// @param encoded A string HashPassword produced.
/// @param password The candidate password.
/// @returns true iff the password matches.
auto VerifyPassword(std::string_view encoded, std::string_view password)
    -> bool;

/// Overwrite a string's bytes with zeros before it is released. Best
/// effort: it clears the buffer the string owns, not copies the
/// caller already made.
/// @param s String to wipe; left empty.
auto Wipe(std::string &s) -> void;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_PASSWORD_H_
