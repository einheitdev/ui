/// @file session.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/session.h"

#include <sodium.h>

#include <algorithm>
#include <utility>

#include "einheit/ui/auth/password.h"

namespace einheit::ui::auth {
namespace {

constexpr std::size_t kTokenBytes = 32;
// sodium's URL-safe base64 without padding: 4 * ceil(32 / 3) - 1.
constexpr std::size_t kTokenChars = 43;
constexpr int kB64Variant = sodium_base64_VARIANT_URLSAFE_NO_PADDING;

auto Digest(std::string_view token) -> std::string {
  std::string key(crypto_generichash_BYTES, '\0');
  crypto_generichash(reinterpret_cast<unsigned char *>(key.data()),
                     key.size(),
                     reinterpret_cast<const unsigned char *>(token.data()),
                     token.size(), nullptr, 0);
  return key;
}

// A token from a cookie is attacker input. Anything that is not the
// shape Create hands out is refused before it is hashed or looked up.
auto WellFormed(std::string_view token) -> bool {
  if (token.size() != kTokenChars) return false;
  return std::all_of(token.begin(), token.end(), [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
  });
}

}  // namespace

auto SteadyNow() -> std::chrono::steady_clock::time_point {
  return std::chrono::steady_clock::now();
}

auto CredentialTag(std::string_view encoded_hash) -> std::string {
  EnsureCryptoInit();
  unsigned char out[16];
  crypto_generichash(
      out, sizeof(out),
      reinterpret_cast<const unsigned char *>(encoded_hash.data()),
      encoded_hash.size(), nullptr, 0);
  char hex[sizeof(out) * 2 + 1];
  sodium_bin2hex(hex, sizeof(hex), out, sizeof(out));
  return hex;
}

SessionStore::SessionStore(SessionConfig cfg, Clock clock)
    : cfg_(cfg), clock_(std::move(clock)) {
  EnsureCryptoInit();
}

auto SessionStore::Expired(const Session &s,
                           std::chrono::steady_clock::time_point now) const
    -> bool {
  return now - s.last_seen >= cfg_.idle_timeout ||
         now - s.created >= cfg_.absolute_timeout;
}

auto SessionStore::SweepLocked(std::chrono::steady_clock::time_point now)
    -> void {
  std::erase_if(sessions_,
                [&](const auto &kv) { return Expired(kv.second, now); });
}

auto SessionStore::Create(std::string user, std::string credential_tag)
    -> std::string {
  if (!EnsureCryptoInit()) return {};
  unsigned char raw[kTokenBytes];
  randombytes_buf(raw, sizeof(raw));
  char b64[sodium_base64_ENCODED_LEN(kTokenBytes, kB64Variant)];
  sodium_bin2base64(b64, sizeof(b64), raw, sizeof(raw), kB64Variant);
  sodium_memzero(raw, sizeof(raw));
  std::string token(b64);
  sodium_memzero(b64, sizeof(b64));

  const auto now = clock_();
  std::lock_guard<std::mutex> lock(mu_);
  SweepLocked(now);
  while (!sessions_.empty() && sessions_.size() >= cfg_.max_sessions) {
    auto oldest = std::min_element(
        sessions_.begin(), sessions_.end(), [](const auto &a, const auto &b) {
          return a.second.last_seen < b.second.last_seen;
        });
    sessions_.erase(oldest);
  }
  sessions_[Digest(token)] = Session{
      .user = std::move(user),
      .credential_tag = std::move(credential_tag),
      .created = now,
      .last_seen = now,
  };
  return token;
}

auto SessionStore::Lookup(std::string_view token) -> std::optional<Session> {
  if (!WellFormed(token)) return std::nullopt;
  const auto key = Digest(token);
  const auto now = clock_();
  std::lock_guard<std::mutex> lock(mu_);
  auto it = sessions_.find(key);
  if (it == sessions_.end()) return std::nullopt;
  if (Expired(it->second, now)) {
    sessions_.erase(it);
    return std::nullopt;
  }
  it->second.last_seen = now;
  return it->second;
}

auto SessionStore::Revoke(std::string_view token) -> bool {
  if (!WellFormed(token)) return false;
  const auto key = Digest(token);
  std::lock_guard<std::mutex> lock(mu_);
  return sessions_.erase(key) > 0;
}

auto SessionStore::RevokeUser(std::string_view user) -> std::size_t {
  std::lock_guard<std::mutex> lock(mu_);
  return std::erase_if(sessions_,
                       [&](const auto &kv) { return kv.second.user == user; });
}

auto SessionStore::Size() const -> std::size_t {
  std::lock_guard<std::mutex> lock(mu_);
  return sessions_.size();
}

}  // namespace einheit::ui::auth
