/// @file rate_limit.h
/// @brief Failed-login limiting per source address.
///
/// After `max_failures` wrong passwords from one address within
/// `window`, that address may not try again for `lockout`. While it
/// is locked out its attempts are refused before any password is
/// checked, so a locked-out guesser learns nothing and costs the
/// server no argon2 work.
///
/// A successful login does not clear the count. If it did, anyone
/// holding one account could log into it between guesses at another
/// and never be locked out.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_RATE_LIMIT_H_
#define INCLUDE_EINHEIT_UI_AUTH_RATE_LIMIT_H_

#include <chrono>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "einheit/ui/auth/session.h"

namespace einheit::ui::auth {

/// Limits for LoginRateLimiter.
struct RateLimitConfig {
  /// Wrong passwords allowed within `window` before a lockout.
  int max_failures = 5;
  /// Period over which failures are counted.
  std::chrono::seconds window{std::chrono::minutes(15)};
  /// How long a locked-out address must wait.
  std::chrono::seconds lockout{std::chrono::minutes(15)};
  /// Upper bound on addresses tracked. Past it the stalest entry is
  /// dropped, so the table cannot be grown without bound.
  std::size_t max_tracked = 4096;
};

/// Per-address failed-login counter. Thread-safe.
class LoginRateLimiter {
 public:
  /// @param cfg Limits.
  /// @param clock Time source.
  explicit LoginRateLimiter(RateLimitConfig cfg = RateLimitConfig{},
                            Clock clock = SteadyNow);

  /// Whether `source` may attempt a login now.
  /// @param source Client address.
  /// @returns nullopt if it may, else how long it must wait.
  auto RetryAfter(std::string_view source)
      -> std::optional<std::chrono::seconds>;

  /// Count a wrong password from `source`.
  /// @param source Client address.
  auto RecordFailure(std::string_view source) -> void;

 private:
  struct Entry {
    int failures = 0;
    std::chrono::steady_clock::time_point first_failure;
    std::chrono::steady_clock::time_point blocked_until;
  };

  auto Stale(const Entry &e, std::chrono::steady_clock::time_point now) const
      -> bool;

  RateLimitConfig cfg_;
  Clock clock_;
  std::mutex mu_;
  std::unordered_map<std::string, Entry> entries_;
};

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_RATE_LIMIT_H_
