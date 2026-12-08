/// @file authenticator.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/authenticator.h"

#include <sodium.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstring>
#include <format>
#include <utility>

namespace einheit::ui::auth {
namespace {

auto SameTime(const timespec &a, const timespec &b) -> bool {
  return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}

// Two tags of equal length, compared without an early exit.
auto TagsEqual(std::string_view a, std::string_view b) -> bool {
  if (a.size() != b.size() || a.empty()) return false;
  return sodium_memcmp(a.data(), b.data(), a.size()) == 0;
}

}  // namespace

auto Authenticator::Stamp::operator==(const Stamp &o) const -> bool {
  return dev == o.dev && ino == o.ino && size == o.size &&
         SameTime(mtime, o.mtime) && SameTime(ctime, o.ctime);
}

Authenticator::Authenticator(AuthenticatorConfig cfg, Clock clock)
    : cfg_(std::move(cfg)),
      clock_(clock),
      sessions_(cfg_.session, clock),
      limiter_(cfg_.rate, clock),
      setup_limiter_(cfg_.rate, clock) {
  EnsureCryptoInit();
  // Made now rather than on the first unknown name, so that first
  // answer is not the one slow enough to tell an account apart.
  DummyHash();
}

auto Authenticator::MaybeReloadLocked() -> void {
  const auto now = clock_();
  if (loaded_once_ && now < next_check_) return;
  next_check_ = now + cfg_.reload_interval;

  struct stat st{};
  std::optional<Stamp> stamp;
  if (::stat(cfg_.users_path.c_str(), &st) == 0) {
    stamp = Stamp{
        .dev = st.st_dev,
        .ino = st.st_ino,
        .size = st.st_size,
        .mtime = st.st_mtim,
        .ctime = st.st_ctim,
    };
  } else if (errno != ENOENT) {
    // A path we cannot even stat is not "no accounts": it is a file
    // that may hold accounts we cannot see. Fail closed.
    users_.clear();
    state_ = DirectoryState::Unreadable;
    state_detail_ =
        std::format("{}: {}", cfg_.users_path, std::strerror(errno));
    stamp_.reset();
    loaded_once_ = true;
    return;
  }
  if (loaded_once_ && stamp == stamp_) return;
  loaded_once_ = true;
  stamp_ = stamp;

  auto loaded = LoadUsersFile(cfg_.users_path);
  if (!loaded) {
    users_.clear();
    if (loaded.error().code == UserStoreError::NotFound) {
      state_ = DirectoryState::NoUsers;
      state_detail_.clear();
    } else {
      state_ = DirectoryState::Unreadable;
      state_detail_ = loaded.error().message;
    }
    return;
  }
  users_ = std::move(*loaded);
  state_ = users_.empty() ? DirectoryState::NoUsers : DirectoryState::Ready;
  state_detail_.clear();
}

auto Authenticator::SetupRetryAfter(std::string_view source)
    -> std::optional<std::chrono::seconds> {
  return setup_limiter_.RetryAfter(source);
}

auto Authenticator::RecordSetupFailure(std::string_view source) -> void {
  setup_limiter_.RecordFailure(source);
}

auto Authenticator::ReloadNow() -> void {
  std::lock_guard<std::mutex> lock(dir_mu_);
  next_check_ = clock_();
}

auto Authenticator::State() -> DirectoryState {
  std::lock_guard<std::mutex> lock(dir_mu_);
  MaybeReloadLocked();
  return state_;
}

auto Authenticator::StateDetail() -> std::string {
  std::lock_guard<std::mutex> lock(dir_mu_);
  MaybeReloadLocked();
  return state_detail_;
}

auto Authenticator::DummyHash() -> const std::string & {
  std::call_once(dummy_once_, [this] {
    unsigned char raw[24];
    randombytes_buf(raw, sizeof(raw));
    char hex[sizeof(raw) * 2 + 1];
    sodium_bin2hex(hex, sizeof(hex), raw, sizeof(raw));
    auto h = HashPassword(hex, cfg_.dummy_cost);
    dummy_hash_ = h ? *h : std::string();
  });
  return dummy_hash_;
}

auto Authenticator::Login(std::string_view user, std::string_view password,
                          std::string_view source) -> LoginResult {
  LoginResult out;
  if (auto wait = limiter_.RetryAfter(source)) {
    out.status = LoginStatus::RateLimited;
    out.retry_after = *wait;
    return out;
  }

  std::optional<UserRecord> rec;
  {
    std::lock_guard<std::mutex> lock(dir_mu_);
    MaybeReloadLocked();
    if (state_ == DirectoryState::NoUsers) {
      out.status = LoginStatus::NoUsers;
      return out;
    }
    if (state_ == DirectoryState::Unreadable) {
      out.status = LoginStatus::Unavailable;
      return out;
    }
    if (const auto *u = FindUser(users_, user)) rec = *u;
  }
  out.known_user = rec.has_value();

  // An unknown name still costs one full argon2id check, against a
  // hash nobody knows the password to, so the response time does not
  // say whether the account exists.
  const std::string &hash = rec ? rec->hash : DummyHash();
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(verify_mu_);
    ok = VerifyPassword(hash, password);
  }
  if (!ok || !rec) {
    limiter_.RecordFailure(source);
    out.status = LoginStatus::BadCredentials;
    return out;
  }

  out.token = sessions_.Create(rec->name, CredentialTag(rec->hash));
  out.status = out.token.empty() ? LoginStatus::Unavailable : LoginStatus::Ok;
  return out;
}

auto Authenticator::Authenticate(std::string_view token)
    -> std::optional<Principal> {
  auto s = sessions_.Lookup(token);
  if (!s) return std::nullopt;
  std::lock_guard<std::mutex> lock(dir_mu_);
  MaybeReloadLocked();
  const auto *u = state_ == DirectoryState::Ready
                      ? FindUser(users_, s->user)
                      : nullptr;
  if (u == nullptr || !TagsEqual(CredentialTag(u->hash), s->credential_tag)) {
    // The account is gone, or its password changed since this session
    // opened. Either way the session ends here, not at its timeout.
    sessions_.Revoke(token);
    return std::nullopt;
  }
  return Principal{.user = u->name, .role = u->role};
}

auto Authenticator::Logout(std::string_view token) -> void {
  sessions_.Revoke(token);
}

}  // namespace einheit::ui::auth
