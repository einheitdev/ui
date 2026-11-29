/// @file rate_limit.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/rate_limit.h"

#include <algorithm>
#include <utility>

namespace einheit::ui::auth {

LoginRateLimiter::LoginRateLimiter(RateLimitConfig cfg, Clock clock)
    : cfg_(cfg), clock_(std::move(clock)) {}

auto LoginRateLimiter::Stale(const Entry &e,
                             std::chrono::steady_clock::time_point now) const
    -> bool {
  return now >= e.blocked_until && now - e.first_failure >= cfg_.window;
}

auto LoginRateLimiter::RetryAfter(std::string_view source)
    -> std::optional<std::chrono::seconds> {
  const auto now = clock_();
  std::lock_guard<std::mutex> lock(mu_);
  auto it = entries_.find(std::string(source));
  if (it == entries_.end()) return std::nullopt;
  if (now < it->second.blocked_until) {
    // Round up, so "Retry-After: 0" is never sent to a client that
    // would in fact be refused.
    return std::chrono::ceil<std::chrono::seconds>(
        it->second.blocked_until - now);
  }
  if (Stale(it->second, now)) entries_.erase(it);
  return std::nullopt;
}

auto LoginRateLimiter::RecordFailure(std::string_view source) -> void {
  const auto now = clock_();
  std::lock_guard<std::mutex> lock(mu_);
  auto it = entries_.find(std::string(source));
  if (it == entries_.end()) {
    if (entries_.size() >= cfg_.max_tracked) {
      std::erase_if(entries_,
                    [&](const auto &kv) { return Stale(kv.second, now); });
    }
    if (entries_.size() >= cfg_.max_tracked) {
      auto stalest = std::min_element(
          entries_.begin(), entries_.end(), [](const auto &a, const auto &b) {
            return a.second.first_failure < b.second.first_failure;
          });
      entries_.erase(stalest);
    }
    it = entries_.emplace(std::string(source), Entry{}).first;
  }
  auto &e = it->second;
  if (e.failures == 0 || now - e.first_failure >= cfg_.window) {
    e.failures = 0;
    e.first_failure = now;
  }
  ++e.failures;
  if (e.failures >= cfg_.max_failures) {
    e.blocked_until = now + cfg_.lockout;
    // The lockout is the penalty for this round; the next round of
    // counting starts when it ends.
    e.failures = 0;
    e.first_failure = e.blocked_until;
  }
}

}  // namespace einheit::ui::auth
