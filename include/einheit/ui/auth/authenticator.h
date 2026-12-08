/// @file authenticator.h
/// @brief Login, session and account-file state for one UI process.
///
/// Owns the three pieces the HTTP gate asks about: the account file
/// (reloaded when it changes on disk, so an account the CLI creates
/// takes effect without a restart), the session table, and the
/// failed-login limiter. Crow-free, so the whole login decision is
/// unit-tested without a server; `gate.h` is the thin HTTP layer.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_AUTHENTICATOR_H_
#define INCLUDE_EINHEIT_UI_AUTH_AUTHENTICATOR_H_

#include <sys/stat.h>

#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "einheit/ui/auth/password.h"
#include "einheit/ui/auth/rate_limit.h"
#include "einheit/ui/auth/session.h"
#include "einheit/ui/auth/user_store.h"

namespace einheit::ui::auth {

/// Configuration for an Authenticator.
struct AuthenticatorConfig {
  /// Path of the account file.
  std::string users_path;
  /// Session lifetime limits.
  SessionConfig session;
  /// Failed-login limits.
  RateLimitConfig rate;
  /// How often the account file is re-checked for changes.
  std::chrono::milliseconds reload_interval{std::chrono::seconds(1)};
  /// Cost of the stand-in hash checked when a login names an account
  /// that does not exist, so that answer takes as long as a wrong
  /// password for a real one. Match the cost real hashes are made
  /// with.
  HashCost dummy_cost;
};

/// Whether the UI has accounts to check against.
enum class DirectoryState {
  /// No account file, or one with no accounts. Nothing is served
  /// until an operator creates an account.
  NoUsers,
  /// Accounts loaded.
  Ready,
  /// The account file exists and cannot be read or parsed. Nothing is
  /// served: fail closed.
  Unreadable,
};

/// An authenticated caller.
struct Principal {
  /// Login name.
  std::string user;
  /// The account's role as the file says now, not as it was at login.
  Role role = Role::Viewer;
};

/// How a login attempt resolved.
enum class LoginStatus {
  /// Session opened.
  Ok,
  /// Wrong name or password. Deliberately one answer for both.
  BadCredentials,
  /// Too many failures from this address.
  RateLimited,
  /// There are no accounts yet.
  NoUsers,
  /// The account file is unreadable, or the server could not open a
  /// session.
  Unavailable,
};

/// The result of Login.
struct LoginResult {
  /// Outcome.
  LoginStatus status = LoginStatus::BadCredentials;
  /// Session token when status is Ok.
  std::string token;
  /// How long to wait when status is RateLimited.
  std::chrono::seconds retry_after{0};
  /// Whether the name was a real account. For the server log only;
  /// never shown to the client.
  bool known_user = false;
};

/// Account file + sessions + limiter. Thread-safe.
class Authenticator {
 public:
  /// @param cfg Configuration.
  /// @param clock Time source for sessions, limiter and reloads.
  explicit Authenticator(AuthenticatorConfig cfg, Clock clock = SteadyNow);

  /// How long an address that sent too many wrong setup codes must
  /// still wait, or nothing. Counted apart from wrong passwords, by a
  /// limiter of the same settings.
  /// @param source The caller's address.
  auto SetupRetryAfter(std::string_view source)
      -> std::optional<std::chrono::seconds>;

  /// Count one wrong setup code against an address.
  /// @param source The caller's address.
  auto RecordSetupFailure(std::string_view source) -> void;

  /// Read the account file again at the next request, without waiting
  /// out the reload interval: an account was just made.
  auto ReloadNow() -> void;

  /// Current state of the account file, reloading it first if it is
  /// due a check and has changed.
  auto State() -> DirectoryState;

  /// Why the account file is unreadable, when State() is Unreadable.
  auto StateDetail() -> std::string;

  /// Attempt a login.
  /// @param user Login name as typed.
  /// @param password Password as typed. Never stored or logged.
  /// @param source Client address, for rate limiting.
  /// @returns The outcome and, on success, a session token.
  auto Login(std::string_view user, std::string_view password,
             std::string_view source) -> LoginResult;

  /// Resolve a session token to its holder. Fails for an expired
  /// session, and for one whose account has since been removed or
  /// had its password changed.
  /// @param token Token from the cookie.
  /// @returns The principal, or nullopt.
  auto Authenticate(std::string_view token) -> std::optional<Principal>;

  /// End a session.
  /// @param token Token from the cookie.
  auto Logout(std::string_view token) -> void;

 private:
  struct Stamp {
    dev_t dev = 0;
    ino_t ino = 0;
    off_t size = 0;
    timespec mtime{};
    timespec ctime{};
    auto operator==(const Stamp &o) const -> bool;
  };

  auto MaybeReloadLocked() -> void;
  auto DummyHash() -> const std::string &;

  AuthenticatorConfig cfg_;
  Clock clock_;
  SessionStore sessions_;
  LoginRateLimiter limiter_;
  LoginRateLimiter setup_limiter_;

  std::mutex dir_mu_;
  bool loaded_once_ = false;
  std::chrono::steady_clock::time_point next_check_{};
  std::optional<Stamp> stamp_;
  DirectoryState state_ = DirectoryState::NoUsers;
  std::string state_detail_;
  std::vector<UserRecord> users_;

  // argon2id at the real cost is 64 MiB a go. Serialising checks
  // bounds a burst of logins to one such buffer instead of one per
  // worker thread.
  std::mutex verify_mu_;
  std::once_flag dummy_once_;
  std::string dummy_hash_;
};

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_AUTHENTICATOR_H_
