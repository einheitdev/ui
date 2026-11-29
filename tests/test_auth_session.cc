/// @file test_auth_session.cc
/// @brief Sessions, the login limiter, and the Authenticator that
/// combines them with the account file.
// Copyright (c) 2026 Einheit Networks

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <string>

#include "einheit/ui/auth/authenticator.h"
#include "einheit/ui/auth/password.h"
#include "einheit/ui/auth/rate_limit.h"
#include "einheit/ui/auth/session.h"
#include "einheit/ui/auth/user_store.h"

namespace einheit::ui::auth {
namespace {

namespace fs = std::filesystem;
using std::chrono::hours;
using std::chrono::minutes;
using std::chrono::seconds;

// A clock the test moves by hand.
struct FakeClock {
  std::shared_ptr<std::chrono::steady_clock::time_point> now =
      std::make_shared<std::chrono::steady_clock::time_point>(
          std::chrono::steady_clock::time_point{} + hours(1000));
  auto Fn() const -> Clock {
    return [n = now] { return *n; };
  }
  auto Advance(std::chrono::steady_clock::duration d) -> void { *now += d; }
};

TEST(Sessions, TokenIsLongRandomAndUrlSafe) {
  SessionStore s;
  const auto a = s.Create("alice", "tag");
  const auto b = s.Create("alice", "tag");
  EXPECT_EQ(a.size(), 43u);
  EXPECT_NE(a, b);
  EXPECT_EQ(a.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop"
                                "qrstuvwxyz0123456789-_"),
            std::string::npos);
}

TEST(Sessions, LookupFindsTheHolder) {
  SessionStore s;
  const auto t = s.Create("alice", "tag1");
  auto got = s.Lookup(t);
  ASSERT_TRUE(got.has_value());
  EXPECT_EQ(got->user, "alice");
  EXPECT_EQ(got->credential_tag, "tag1");
}

TEST(Sessions, MalformedOrUnknownTokensFindNothing) {
  SessionStore s;
  const auto t = s.Create("alice", "tag");
  EXPECT_FALSE(s.Lookup("").has_value());
  EXPECT_FALSE(s.Lookup(t.substr(1)).has_value());
  EXPECT_FALSE(s.Lookup(t + "A").has_value());
  std::string flipped = t;
  flipped[0] = flipped[0] == 'A' ? 'B' : 'A';
  EXPECT_FALSE(s.Lookup(flipped).has_value());
  EXPECT_FALSE(s.Lookup(std::string(43, '!')).has_value());
}

TEST(Sessions, IdleTimeoutEndsAnUnusedSession) {
  FakeClock clk;
  SessionStore s(SessionConfig{.idle_timeout = minutes(15)}, clk.Fn());
  const auto t = s.Create("alice", "tag");
  clk.Advance(minutes(14));
  EXPECT_TRUE(s.Lookup(t).has_value());
  // Use resets the idle clock.
  clk.Advance(minutes(14));
  EXPECT_TRUE(s.Lookup(t).has_value());
  clk.Advance(minutes(15));
  EXPECT_FALSE(s.Lookup(t).has_value());
  EXPECT_EQ(s.Size(), 0u);
}

TEST(Sessions, AbsoluteTimeoutEndsEvenABusySession) {
  FakeClock clk;
  SessionStore s(SessionConfig{.idle_timeout = minutes(15),
                               .absolute_timeout = hours(1)},
                 clk.Fn());
  const auto t = s.Create("alice", "tag");
  for (int i = 0; i < 5; ++i) {
    clk.Advance(minutes(10));
    EXPECT_TRUE(s.Lookup(t).has_value()) << i;
  }
  clk.Advance(minutes(10));
  EXPECT_FALSE(s.Lookup(t).has_value());
}

TEST(Sessions, RevokeAndRevokeUser) {
  SessionStore s;
  const auto a1 = s.Create("alice", "t");
  const auto a2 = s.Create("alice", "t");
  const auto b = s.Create("bob", "t");
  EXPECT_TRUE(s.Revoke(a1));
  EXPECT_FALSE(s.Revoke(a1));
  EXPECT_FALSE(s.Lookup(a1).has_value());
  EXPECT_EQ(s.RevokeUser("alice"), 1u);
  EXPECT_FALSE(s.Lookup(a2).has_value());
  EXPECT_TRUE(s.Lookup(b).has_value());
}

TEST(Sessions, CapDropsTheLeastRecentlyUsed) {
  FakeClock clk;
  SessionStore s(SessionConfig{.max_sessions = 2}, clk.Fn());
  const auto a = s.Create("a", "t");
  clk.Advance(seconds(1));
  const auto b = s.Create("b", "t");
  clk.Advance(seconds(1));
  ASSERT_TRUE(s.Lookup(a).has_value());
  clk.Advance(seconds(1));
  const auto c = s.Create("c", "t");
  EXPECT_EQ(s.Size(), 2u);
  EXPECT_TRUE(s.Lookup(a).has_value());
  EXPECT_FALSE(s.Lookup(b).has_value());
  EXPECT_TRUE(s.Lookup(c).has_value());
}

TEST(Sessions, CredentialTagFollowsTheHash) {
  EXPECT_EQ(CredentialTag("$argon2id$x"), CredentialTag("$argon2id$x"));
  EXPECT_NE(CredentialTag("$argon2id$x"), CredentialTag("$argon2id$y"));
  EXPECT_EQ(CredentialTag("$argon2id$x").size(), 32u);
}

TEST(RateLimit, LocksOutAfterMaxFailures) {
  FakeClock clk;
  LoginRateLimiter rl(RateLimitConfig{.max_failures = 3,
                                      .window = minutes(10),
                                      .lockout = minutes(5)},
                      clk.Fn());
  for (int i = 0; i < 2; ++i) {
    EXPECT_FALSE(rl.RetryAfter("10.0.0.1").has_value());
    rl.RecordFailure("10.0.0.1");
  }
  EXPECT_FALSE(rl.RetryAfter("10.0.0.1").has_value());
  rl.RecordFailure("10.0.0.1");
  auto wait = rl.RetryAfter("10.0.0.1");
  ASSERT_TRUE(wait.has_value());
  EXPECT_EQ(*wait, minutes(5));
  // Another address is unaffected.
  EXPECT_FALSE(rl.RetryAfter("10.0.0.2").has_value());
  clk.Advance(minutes(4) + seconds(30));
  wait = rl.RetryAfter("10.0.0.1");
  ASSERT_TRUE(wait.has_value());
  EXPECT_EQ(*wait, seconds(30));
  clk.Advance(seconds(30));
  EXPECT_FALSE(rl.RetryAfter("10.0.0.1").has_value());
}

TEST(RateLimit, FailuresOutsideTheWindowDoNotAccumulate) {
  FakeClock clk;
  LoginRateLimiter rl(RateLimitConfig{.max_failures = 3,
                                      .window = minutes(10)},
                      clk.Fn());
  rl.RecordFailure("a");
  rl.RecordFailure("a");
  clk.Advance(minutes(11));
  rl.RecordFailure("a");
  EXPECT_FALSE(rl.RetryAfter("a").has_value());
}

TEST(RateLimit, TableIsBounded) {
  FakeClock clk;
  LoginRateLimiter rl(RateLimitConfig{.max_failures = 1, .max_tracked = 3},
                      clk.Fn());
  for (int i = 0; i < 10; ++i) {
    rl.RecordFailure(std::format("10.0.0.{}", i));
    clk.Advance(seconds(1));
  }
  // The newest are still locked out; the table did not grow past 3.
  EXPECT_TRUE(rl.RetryAfter("10.0.0.9").has_value());
  EXPECT_FALSE(rl.RetryAfter("10.0.0.0").has_value());
}

class AuthenticatorTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           std::format("einheit-ui-authn-{}", ::getpid());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    cfg_.users_path = (dir_ / "ui-users").string();
    cfg_.reload_interval = std::chrono::milliseconds(0);
    cfg_.dummy_cost = MinimumCost();
    cfg_.rate.max_failures = 3;
  }
  void TearDown() override { fs::remove_all(dir_); }

  auto Put(const std::string &name, Role role, const std::string &pw)
      -> void {
    auto users = LoadUsersFile(cfg_.users_path);
    std::vector<UserRecord> list = users ? *users : std::vector<UserRecord>{};
    UpsertUser(list, {.name = name,
                      .role = role,
                      .hash = *HashPassword(pw, MinimumCost())});
    ASSERT_TRUE(WriteUsersFile(cfg_.users_path, list).has_value());
  }

  fs::path dir_;
  AuthenticatorConfig cfg_;
  FakeClock clk_;
};

TEST_F(AuthenticatorTest, NoFileMeansNoUsersAndNoLogin) {
  Authenticator a(cfg_, clk_.Fn());
  EXPECT_EQ(a.State(), DirectoryState::NoUsers);
  EXPECT_EQ(a.Login("alice", "whatever pw", "1.2.3.4").status,
            LoginStatus::NoUsers);
}

TEST_F(AuthenticatorTest, AnAccountCreatedLaterIsPickedUp) {
  Authenticator a(cfg_, clk_.Fn());
  EXPECT_EQ(a.State(), DirectoryState::NoUsers);
  Put("alice", Role::Admin, "alice's password");
  EXPECT_EQ(a.State(), DirectoryState::Ready);
}

TEST_F(AuthenticatorTest, RightPasswordOpensASession) {
  Put("alice", Role::Operator, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  auto r = a.Login("alice", "alice's password", "1.2.3.4");
  ASSERT_EQ(r.status, LoginStatus::Ok);
  EXPECT_TRUE(r.known_user);
  auto p = a.Authenticate(r.token);
  ASSERT_TRUE(p.has_value());
  EXPECT_EQ(p->user, "alice");
  EXPECT_EQ(p->role, Role::Operator);
  a.Logout(r.token);
  EXPECT_FALSE(a.Authenticate(r.token).has_value());
}

TEST_F(AuthenticatorTest, WrongPasswordAndUnknownUserLookTheSame) {
  Put("alice", Role::Admin, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  auto wrong = a.Login("alice", "not the password", "1.2.3.4");
  auto unknown = a.Login("mallory", "alice's password", "1.2.3.5");
  EXPECT_EQ(wrong.status, LoginStatus::BadCredentials);
  EXPECT_EQ(unknown.status, LoginStatus::BadCredentials);
  EXPECT_TRUE(wrong.token.empty());
  EXPECT_TRUE(unknown.token.empty());
  EXPECT_TRUE(wrong.known_user);
  EXPECT_FALSE(unknown.known_user);
}

TEST_F(AuthenticatorTest, RepeatedFailuresAreRateLimitedEvenWithTheRightPw) {
  Put("alice", Role::Admin, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(a.Login("alice", "guess guess", "6.6.6.6").status,
              LoginStatus::BadCredentials);
  }
  auto r = a.Login("alice", "alice's password", "6.6.6.6");
  EXPECT_EQ(r.status, LoginStatus::RateLimited);
  EXPECT_GT(r.retry_after.count(), 0);
  EXPECT_TRUE(r.token.empty());
  // Another address may still log in.
  EXPECT_EQ(a.Login("alice", "alice's password", "1.1.1.1").status,
            LoginStatus::Ok);
  clk_.Advance(cfg_.rate.lockout);
  EXPECT_EQ(a.Login("alice", "alice's password", "6.6.6.6").status,
            LoginStatus::Ok);
}

TEST_F(AuthenticatorTest, PasswordChangeEndsExistingSessions) {
  Put("alice", Role::Admin, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  const auto t = a.Login("alice", "alice's password", "1.2.3.4").token;
  ASSERT_TRUE(a.Authenticate(t).has_value());
  Put("alice", Role::Admin, "a new password");
  EXPECT_FALSE(a.Authenticate(t).has_value());
}

TEST_F(AuthenticatorTest, RoleChangeAppliesToALiveSession) {
  Put("alice", Role::Admin, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  const auto t = a.Login("alice", "alice's password", "1.2.3.4").token;
  // Same hash, new role: rewrite the record without re-hashing.
  auto users = *LoadUsersFile(cfg_.users_path);
  users[0].role = Role::Viewer;
  ASSERT_TRUE(WriteUsersFile(cfg_.users_path, users).has_value());
  auto p = a.Authenticate(t);
  ASSERT_TRUE(p.has_value());
  EXPECT_EQ(p->role, Role::Viewer);
}

TEST_F(AuthenticatorTest, RemovingTheAccountEndsItsSessions) {
  Put("alice", Role::Admin, "alice's password");
  Put("bob", Role::Viewer, "bob's password");
  Authenticator a(cfg_, clk_.Fn());
  const auto t = a.Login("alice", "alice's password", "1.2.3.4").token;
  auto users = *LoadUsersFile(cfg_.users_path);
  RemoveUser(users, "alice");
  ASSERT_TRUE(WriteUsersFile(cfg_.users_path, users).has_value());
  EXPECT_FALSE(a.Authenticate(t).has_value());
}

TEST_F(AuthenticatorTest, AMalformedFileFailsClosed) {
  Put("alice", Role::Admin, "alice's password");
  Authenticator a(cfg_, clk_.Fn());
  const auto t = a.Login("alice", "alice's password", "1.2.3.4").token;
  std::ofstream(cfg_.users_path, std::ios::app) << "garbage\n";
  EXPECT_EQ(a.State(), DirectoryState::Unreadable);
  EXPECT_NE(a.StateDetail().find("line"), std::string::npos);
  EXPECT_FALSE(a.Authenticate(t).has_value());
  EXPECT_EQ(a.Login("alice", "alice's password", "1.2.3.4").status,
            LoginStatus::Unavailable);
}

TEST_F(AuthenticatorTest, EmptyFileIsNoUsers) {
  ASSERT_TRUE(WriteUsersFile(cfg_.users_path, {}).has_value());
  Authenticator a(cfg_, clk_.Fn());
  EXPECT_EQ(a.State(), DirectoryState::NoUsers);
}

TEST_F(AuthenticatorTest, ReloadIsThrottled) {
  cfg_.reload_interval = std::chrono::seconds(5);
  Authenticator a(cfg_, clk_.Fn());
  EXPECT_EQ(a.State(), DirectoryState::NoUsers);
  Put("alice", Role::Admin, "alice's password");
  EXPECT_EQ(a.State(), DirectoryState::NoUsers);
  clk_.Advance(std::chrono::seconds(5));
  EXPECT_EQ(a.State(), DirectoryState::Ready);
}

}  // namespace
}  // namespace einheit::ui::auth
