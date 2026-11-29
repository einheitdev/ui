/// @file session.h
/// @brief Server-side login sessions.
///
/// A session is a random 256-bit token the browser holds in a cookie
/// and the server holds only as a BLAKE2b digest. Looking a token up
/// by its digest means a lookup's timing says nothing about how much
/// of a guessed token was right, and a memory dump of the table does
/// not hand out live cookies.
///
/// Sessions expire after an idle timeout (no request for that long)
/// and an absolute timeout (however busy), and are removed on logout.
/// Each carries a tag of the credential it was opened with, so the
/// caller can end every session of an account whose password changed.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_SESSION_H_
#define INCLUDE_EINHEIT_UI_AUTH_SESSION_H_

#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace einheit::ui::auth {

/// Monotonic clock the auth types read. Injected so tests can move
/// time without sleeping.
using Clock = std::function<std::chrono::steady_clock::time_point()>;

/// The real clock.
/// @returns steady_clock::now().
auto SteadyNow() -> std::chrono::steady_clock::time_point;

/// Session lifetime limits.
struct SessionConfig {
  /// A session unused for this long is gone.
  std::chrono::seconds idle_timeout{std::chrono::minutes(15)};
  /// A session older than this is gone however busy it is.
  std::chrono::seconds absolute_timeout{std::chrono::hours(12)};
  /// Upper bound on live sessions. Past it the least recently used
  /// session is dropped, so a flood of logins cannot exhaust memory.
  std::size_t max_sessions = 1024;
};

/// What a live session knows about its holder.
struct Session {
  /// Login name.
  std::string user;
  /// Tag of the credential the session was opened with (see
  /// CredentialTag).
  std::string credential_tag;
  /// When the session was opened.
  std::chrono::steady_clock::time_point created;
  /// When it was last used.
  std::chrono::steady_clock::time_point last_seen;
};

/// A short, stable digest of a stored password hash. Changes whenever
/// the password does; reveals nothing about it.
/// @param encoded_hash The stored argon2id string.
/// @returns Hex BLAKE2b-128 of the string.
auto CredentialTag(std::string_view encoded_hash) -> std::string;

/// The table of live sessions. Thread-safe.
class SessionStore {
 public:
  /// @param cfg Lifetime limits.
  /// @param clock Time source.
  explicit SessionStore(SessionConfig cfg = SessionConfig{},
                        Clock clock = SteadyNow);

  /// Open a session.
  /// @param user Login name.
  /// @param credential_tag CredentialTag of the account's hash.
  /// @returns The token to hand the browser. Empty if the system
  ///   random source failed.
  auto Create(std::string user, std::string credential_tag) -> std::string;

  /// Find a live session and mark it used. An expired session is
  /// removed and not returned.
  /// @param token Token from the cookie.
  /// @returns The session, or nullopt.
  auto Lookup(std::string_view token) -> std::optional<Session>;

  /// End a session.
  /// @param token Token from the cookie.
  /// @returns true if a session was removed.
  auto Revoke(std::string_view token) -> bool;

  /// End every session of `user`.
  /// @param user Login name.
  /// @returns Number of sessions removed.
  auto RevokeUser(std::string_view user) -> std::size_t;

  /// Number of sessions held, live or not yet swept.
  auto Size() const -> std::size_t;

 private:
  auto Expired(const Session &s,
               std::chrono::steady_clock::time_point now) const -> bool;
  auto SweepLocked(std::chrono::steady_clock::time_point now) -> void;

  SessionConfig cfg_;
  Clock clock_;
  mutable std::mutex mu_;
  // Keyed by the raw 32-byte BLAKE2b digest of the token.
  std::unordered_map<std::string, Session> sessions_;
};

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_SESSION_H_
