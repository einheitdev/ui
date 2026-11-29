/// @file user_store.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/user_store.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <sstream>
#include <utility>

namespace einheit::ui::auth {
namespace {

auto MakeError(UserStoreError code, std::string msg)
    -> Error<UserStoreError> {
  return Error<UserStoreError>{code, std::move(msg)};
}

auto Trim(std::string_view s) -> std::string_view {
  while (!s.empty() && (s.back() == '\r' || s.back() == ' ' ||
                        s.back() == '\t')) {
    s.remove_suffix(1);
  }
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
    s.remove_prefix(1);
  }
  return s;
}

// The hash is opaque here, but it must at least look like what
// HashPassword writes, so a stray plaintext never reads as an account.
auto LooksLikeHash(std::string_view h) -> bool {
  return h.starts_with("$argon2id$") &&
         h.find_first_of(" \t:") == std::string_view::npos;
}

auto WriteAll(int fd, std::string_view data) -> bool {
  while (!data.empty()) {
    const auto n = ::write(fd, data.data(), data.size());
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    data.remove_prefix(static_cast<std::size_t>(n));
  }
  return true;
}

}  // namespace

auto RoleName(Role role) -> std::string_view {
  switch (role) {
    case Role::Admin:
      return "admin";
    case Role::Operator:
      return "operator";
    case Role::Viewer:
    default:
      return "viewer";
  }
}

auto ParseRoleName(std::string_view name) -> std::optional<Role> {
  if (name == "admin") return Role::Admin;
  if (name == "operator") return Role::Operator;
  if (name == "viewer") return Role::Viewer;
  return std::nullopt;
}

auto ValidUserName(std::string_view name) -> bool {
  if (name.empty() || name.size() > 32) return false;
  const char first = name.front();
  if (!((first >= 'a' && first <= 'z') || first == '_')) return false;
  return std::all_of(name.begin(), name.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '-';
  });
}

auto ParseUsers(std::string_view text)
    -> std::expected<std::vector<UserRecord>, Error<UserStoreError>> {
  std::vector<UserRecord> out;
  std::size_t line_no = 0;
  while (!text.empty()) {
    ++line_no;
    const auto nl = text.find('\n');
    auto line = Trim(text.substr(0, nl));
    text = nl == std::string_view::npos ? std::string_view{}
                                        : text.substr(nl + 1);
    if (line.empty() || line.front() == '#') continue;

    const auto c1 = line.find(':');
    const auto c2 = c1 == std::string_view::npos
                        ? std::string_view::npos
                        : line.find(':', c1 + 1);
    if (c2 == std::string_view::npos) {
      return std::unexpected(MakeError(
          UserStoreError::Malformed,
          std::format("line {}: expected name:role:hash", line_no)));
    }
    const auto name = line.substr(0, c1);
    const auto role_s = line.substr(c1 + 1, c2 - c1 - 1);
    const auto hash = line.substr(c2 + 1);
    if (!ValidUserName(name)) {
      return std::unexpected(MakeError(
          UserStoreError::Malformed,
          std::format("line {}: not a valid user name", line_no)));
    }
    const auto role = ParseRoleName(role_s);
    if (!role) {
      return std::unexpected(MakeError(
          UserStoreError::Malformed,
          std::format("line {}: role must be admin, operator or viewer",
                      line_no)));
    }
    if (!LooksLikeHash(hash)) {
      return std::unexpected(MakeError(
          UserStoreError::Malformed,
          std::format("line {}: not an argon2id hash", line_no)));
    }
    if (FindUser(out, name) != nullptr) {
      return std::unexpected(MakeError(
          UserStoreError::Malformed,
          std::format("line {}: '{}' appears twice", line_no, name)));
    }
    out.push_back(UserRecord{
        .name = std::string(name),
        .role = *role,
        .hash = std::string(hash),
    });
  }
  return out;
}

auto SerializeUsers(const std::vector<UserRecord> &users) -> std::string {
  std::string out =
      "# Web UI accounts: name:role:argon2id-hash. Written by the CLI;\n"
      "# do not edit by hand. Roles: admin, operator, viewer.\n";
  for (const auto &u : users) {
    out += std::format("{}:{}:{}\n", u.name, RoleName(u.role), u.hash);
  }
  return out;
}

auto UpsertUser(std::vector<UserRecord> &users, UserRecord rec) -> bool {
  for (auto &u : users) {
    if (u.name == rec.name) {
      u = std::move(rec);
      return true;
    }
  }
  users.push_back(std::move(rec));
  return false;
}

auto RemoveUser(std::vector<UserRecord> &users, std::string_view name)
    -> bool {
  const auto before = users.size();
  std::erase_if(users,
                [name](const UserRecord &u) { return u.name == name; });
  return users.size() != before;
}

auto FindUser(const std::vector<UserRecord> &users, std::string_view name)
    -> const UserRecord * {
  for (const auto &u : users) {
    if (u.name == name) return &u;
  }
  return nullptr;
}

auto LoadUsersFile(const std::string &path)
    -> std::expected<std::vector<UserRecord>, Error<UserStoreError>> {
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    if (ec && ec != std::errc::no_such_file_or_directory) {
      return std::unexpected(MakeError(
          UserStoreError::Unreadable,
          std::format("{}: {}", path, ec.message())));
    }
    return std::unexpected(MakeError(UserStoreError::NotFound,
                                     path + ": no such file"));
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::unexpected(MakeError(
        UserStoreError::Unreadable,
        std::format("{}: {}", path, std::strerror(errno))));
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  auto parsed = ParseUsers(ss.str());
  if (!parsed) {
    parsed.error().message = path + ": " + parsed.error().message;
  }
  return parsed;
}

auto WriteUsersFile(const std::string &path,
                    const std::vector<UserRecord> &users,
                    const WriteOptions &opts)
    -> std::expected<void, Error<UserStoreError>> {
  const auto fail = [&path](std::string_view what) {
    return std::unexpected(MakeError(
        UserStoreError::WriteFailed,
        std::format("{}: {}: {}", path, what, std::strerror(errno))));
  };
  std::random_device rd;
  const auto tmp = std::format("{}.tmp.{}.{:x}", path, ::getpid(), rd());
  // O_EXCL so a planted file or symlink at the temp name is refused,
  // and the mode is set at creation rather than tightened afterwards.
  const int fd = ::open(tmp.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
                            O_NOFOLLOW,
                        opts.mode);
  if (fd < 0) return fail("create");
  const auto cleanup = [&](std::string_view what) {
    const int saved = errno;
    ::close(fd);
    ::unlink(tmp.c_str());
    errno = saved;
    return fail(what);
  };
  // open() applies the umask; fchmod states the mode exactly.
  if (::fchmod(fd, opts.mode) != 0) return cleanup("chmod");
  if (opts.group && ::fchown(fd, static_cast<uid_t>(-1), *opts.group)) {
    return cleanup("chown");
  }
  if (!WriteAll(fd, SerializeUsers(users))) return cleanup("write");
  if (::fsync(fd) != 0) return cleanup("fsync");
  if (::close(fd) != 0) {
    ::unlink(tmp.c_str());
    return fail("close");
  }
  if (::rename(tmp.c_str(), path.c_str()) != 0) {
    const int saved = errno;
    ::unlink(tmp.c_str());
    errno = saved;
    return fail("rename");
  }
  return {};
}

}  // namespace einheit::ui::auth
