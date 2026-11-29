/// @file test_auth_store.cc
/// @brief Password hashing, the account file, and form decoding.
// Copyright (c) 2026 Einheit Networks

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "einheit/ui/auth/form.h"
#include "einheit/ui/auth/password.h"
#include "einheit/ui/auth/user_store.h"

namespace einheit::ui::auth {
namespace {

namespace fs = std::filesystem;

auto Hash(std::string_view pw) -> std::string {
  auto h = HashPassword(pw, MinimumCost());
  EXPECT_TRUE(h.has_value());
  return h ? *h : std::string();
}

TEST(Password, VerifiesTheRightPasswordOnly) {
  const auto h = Hash("correct horse battery");
  EXPECT_TRUE(h.starts_with("$argon2id$"));
  EXPECT_TRUE(VerifyPassword(h, "correct horse battery"));
  EXPECT_FALSE(VerifyPassword(h, "correct horse batterY"));
  EXPECT_FALSE(VerifyPassword(h, ""));
}

TEST(Password, HashNeverContainsThePassword) {
  const auto h = Hash("plaintext-canary-42");
  EXPECT_EQ(h.find("plaintext-canary-42"), std::string::npos);
}

TEST(Password, SaltMakesEveryHashDifferent) {
  EXPECT_NE(Hash("same password!"), Hash("same password!"));
}

TEST(Password, LengthBoundsAreEnforced) {
  EXPECT_FALSE(HashPassword("short", MinimumCost()).has_value());
  EXPECT_EQ(HashPassword("short", MinimumCost()).error().code,
            PasswordError::BadLength);
  EXPECT_FALSE(HashPassword(std::string(kMaxPasswordLength + 1, 'x'),
                            MinimumCost())
                   .has_value());
  EXPECT_TRUE(HashPassword(std::string(kMinPasswordLength, 'x'),
                           MinimumCost())
                  .has_value());
}

TEST(Password, MalformedHashNeverMatches) {
  EXPECT_FALSE(VerifyPassword("", "anything at all"));
  EXPECT_FALSE(VerifyPassword("$argon2id$garbage", "anything at all"));
  EXPECT_FALSE(VerifyPassword("anything at all", "anything at all"));
}

TEST(Password, WipeClears) {
  std::string s = "secret secret";
  Wipe(s);
  EXPECT_TRUE(s.empty());
}

TEST(Roles, NamesRoundTripAndThereAreThree) {
  for (const auto r : {Role::Viewer, Role::Operator, Role::Admin}) {
    EXPECT_EQ(ParseRoleName(RoleName(r)), r);
  }
  EXPECT_FALSE(ParseRoleName("root").has_value());
  EXPECT_FALSE(ParseRoleName("Admin").has_value());
  EXPECT_FALSE(ParseRoleName("").has_value());
}

TEST(UserName, AcceptsPlainNamesOnly) {
  EXPECT_TRUE(ValidUserName("alice"));
  EXPECT_TRUE(ValidUserName("_svc"));
  EXPECT_TRUE(ValidUserName("ops.team-2"));
  EXPECT_FALSE(ValidUserName(""));
  EXPECT_FALSE(ValidUserName("Alice"));
  EXPECT_FALSE(ValidUserName("1abc"));
  EXPECT_FALSE(ValidUserName("a:b"));
  EXPECT_FALSE(ValidUserName("a b"));
  EXPECT_FALSE(ValidUserName(std::string(33, 'a')));
  EXPECT_TRUE(ValidUserName(std::string(32, 'a')));
}

TEST(UserFile, RoundTrips) {
  std::vector<UserRecord> users = {
      {.name = "alice", .role = Role::Admin, .hash = Hash("alice password")},
      {.name = "bob", .role = Role::Viewer, .hash = Hash("bob password!")},
  };
  auto parsed = ParseUsers(SerializeUsers(users));
  ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
  ASSERT_EQ(parsed->size(), 2u);
  EXPECT_EQ((*parsed)[0].name, "alice");
  EXPECT_EQ((*parsed)[0].role, Role::Admin);
  EXPECT_EQ((*parsed)[1].hash, users[1].hash);
}

TEST(UserFile, CommentsAndBlankLinesAreIgnored) {
  const auto h = Hash("some password");
  auto parsed = ParseUsers("# hi\n\n  \nalice:operator:" + h + "\r\n");
  ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
  ASSERT_EQ(parsed->size(), 1u);
  EXPECT_EQ((*parsed)[0].role, Role::Operator);
}

TEST(UserFile, EmptyFileHasNoUsers) {
  auto parsed = ParseUsers("");
  ASSERT_TRUE(parsed.has_value());
  EXPECT_TRUE(parsed->empty());
}

TEST(UserFile, AnyBadLineRejectsTheWholeFile) {
  const auto h = Hash("some password");
  const std::string good = "alice:admin:" + h + "\n";
  for (const std::string &bad : std::initializer_list<std::string>{
           std::string("bob\n"),
           "bob:admin\n",
           "bob:root:" + h + "\n",
           "Bob:admin:" + h + "\n",
           "bob:admin:plaintextpassword\n",
           "alice:viewer:" + h + "\n",
       }) {
    auto parsed = ParseUsers(good + bad);
    ASSERT_FALSE(parsed.has_value()) << bad;
    EXPECT_EQ(parsed.error().code, UserStoreError::Malformed);
    EXPECT_NE(parsed.error().message.find("line 2"), std::string::npos)
        << parsed.error().message;
  }
}

TEST(UserFile, UpsertReplacesAndRemoveRemoves) {
  std::vector<UserRecord> users;
  EXPECT_FALSE(UpsertUser(users, {.name = "a", .role = Role::Viewer}));
  EXPECT_TRUE(UpsertUser(users, {.name = "a", .role = Role::Admin}));
  ASSERT_EQ(users.size(), 1u);
  EXPECT_EQ(FindUser(users, "a")->role, Role::Admin);
  EXPECT_EQ(FindUser(users, "b"), nullptr);
  EXPECT_FALSE(RemoveUser(users, "b"));
  EXPECT_TRUE(RemoveUser(users, "a"));
  EXPECT_TRUE(users.empty());
}

class UserFileOnDisk : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           std::format("einheit-ui-users-{}", ::getpid());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }
  fs::path dir_;
};

TEST_F(UserFileOnDisk, MissingFileIsNotFound) {
  auto r = LoadUsersFile((dir_ / "nope").string());
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, UserStoreError::NotFound);
}

TEST_F(UserFileOnDisk, WriteIsMode0640AndReadsBack) {
  const auto path = (dir_ / "ui-users").string();
  // A permissive umask must not widen the file.
  const auto old = ::umask(0);
  auto w = WriteUsersFile(path, {{.name = "alice",
                                   .role = Role::Admin,
                                   .hash = Hash("pw pw pw pw")}});
  ::umask(old);
  ASSERT_TRUE(w.has_value()) << w.error().message;
  struct stat st{};
  ASSERT_EQ(::stat(path.c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 07777, 0640u);
  auto r = LoadUsersFile(path);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(r->size(), 1u);
  // No temporary file is left behind.
  int entries = 0;
  for (const auto &e : fs::directory_iterator(dir_)) {
    (void)e;
    ++entries;
  }
  EXPECT_EQ(entries, 1);
}

TEST_F(UserFileOnDisk, MalformedFileSaysWhichLine) {
  const auto path = dir_ / "ui-users";
  std::ofstream(path) << "# ok\nnot a line\n";
  auto r = LoadUsersFile(path.string());
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, UserStoreError::Malformed);
  EXPECT_NE(r.error().message.find("line 2"), std::string::npos);
}

TEST_F(UserFileOnDisk, WriteIntoMissingDirectoryFails) {
  auto w = WriteUsersFile((dir_ / "no" / "such" / "f").string(), {});
  ASSERT_FALSE(w.has_value());
  EXPECT_EQ(w.error().code, UserStoreError::WriteFailed);
}

TEST(Form, DecodesUrlencoding) {
  auto f = ParseForm("user=alice&password=a+b%21%3D%26c&next=%2Fpolicy");
  EXPECT_EQ(f["user"], "alice");
  EXPECT_EQ(f["password"], "a b!=&c");
  EXPECT_EQ(f["next"], "/policy");
}

TEST(Form, KeepsFirstDuplicateAndMalformedEscapes) {
  auto f = ParseForm("a=1&a=2&b=%zz&c=%4&&d");
  EXPECT_EQ(f["a"], "1");
  EXPECT_EQ(f["b"], "%zz");
  EXPECT_EQ(f["c"], "%4");
  EXPECT_TRUE(f.contains("d"));
}

TEST(Form, OversizedBodyIsRefusedWhole) {
  const auto f =
      ParseForm("user=a&password=" + std::string(kMaxFormBytes, 'x'));
  EXPECT_TRUE(f.empty());
}

}  // namespace
}  // namespace einheit::ui::auth
