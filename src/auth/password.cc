/// @file password.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/password.h"

#include <sodium.h>

#include <string>
#include <utility>

namespace einheit::ui::auth {
namespace {

auto MakeError(PasswordError code, std::string msg)
    -> Error<PasswordError> {
  return Error<PasswordError>{code, std::move(msg)};
}

}  // namespace

auto MinimumCost() -> HashCost {
  return HashCost{
      .ops = crypto_pwhash_OPSLIMIT_MIN,
      .mem = crypto_pwhash_MEMLIMIT_MIN,
  };
}

auto EnsureCryptoInit() -> bool {
  // sodium_init is itself thread-safe and idempotent; it returns 1
  // when already initialised, which is success.
  static const bool ok = sodium_init() >= 0;
  return ok;
}

auto HashPassword(std::string_view password, const HashCost &cost)
    -> std::expected<std::string, Error<PasswordError>> {
  if (!EnsureCryptoInit()) {
    return std::unexpected(
        MakeError(PasswordError::CryptoInit, "libsodium init failed"));
  }
  if (password.size() < kMinPasswordLength ||
      password.size() > kMaxPasswordLength) {
    return std::unexpected(MakeError(
        PasswordError::BadLength,
        "a password is " + std::to_string(kMinPasswordLength) + " to " +
            std::to_string(kMaxPasswordLength) + " characters"));
  }
  char out[crypto_pwhash_STRBYTES];
  if (crypto_pwhash_str_alg(out, password.data(), password.size(),
                            cost.ops, cost.mem,
                            crypto_pwhash_ALG_ARGON2ID13) != 0) {
    return std::unexpected(MakeError(
        PasswordError::HashFailed,
        "argon2id failed (not enough memory for the cost?)"));
  }
  return std::string(out);
}

auto VerifyPassword(std::string_view encoded, std::string_view password)
    -> bool {
  if (!EnsureCryptoInit()) return false;
  if (encoded.empty() || encoded.size() >= crypto_pwhash_STRBYTES) {
    return false;
  }
  if (password.size() > kMaxPasswordLength) return false;
  // crypto_pwhash_str_verify wants a NUL-terminated string.
  char buf[crypto_pwhash_STRBYTES] = {};
  encoded.copy(buf, encoded.size());
  return crypto_pwhash_str_verify(buf, password.data(),
                                  password.size()) == 0;
}

auto Wipe(std::string &s) -> void {
  if (!s.empty()) sodium_memzero(s.data(), s.size());
  s.clear();
}

}  // namespace einheit::ui::auth
