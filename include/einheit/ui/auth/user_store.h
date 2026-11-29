/// @file user_store.h
/// @brief The UI account file: who may log in, with which role.
///
/// One account per line, `name:role:hash`, where `hash` is an encoded
/// argon2id string from HashPassword. Blank lines and lines starting
/// with `#` are ignored. Nothing else is accepted: a line that does
/// not parse makes the whole file unreadable, because the only writer
/// is the product CLI and a file it did not write is a file nobody
/// should be logging in against.
///
/// The roles mirror the CLI's three gates (`cli::RoleGate`): admin is
/// AdminOnly, operator is OperatorOrAdmin, viewer is
/// AnyAuthenticated. There is deliberately no fourth.
///
/// Crow-free, like password.h, so the CLI can write the file.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_USER_STORE_H_
#define INCLUDE_EINHEIT_UI_AUTH_USER_STORE_H_

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <sys/types.h>

#include "einheit/ui/error.h"

namespace einheit::ui::auth {

/// A UI account's role. Ordered: a higher value holds every right a
/// lower one does.
enum class Role {
  /// Read-only pages. The CLI's AnyAuthenticated.
  Viewer = 0,
  /// The CLI's OperatorOrAdmin.
  Operator = 1,
  /// The CLI's AdminOnly.
  Admin = 2,
};

/// The role's name as written in the file and on the CLI.
/// @param role Role.
/// @returns "viewer", "operator" or "admin".
auto RoleName(Role role) -> std::string_view;

/// Parse a role name. Exact, lower-case match only.
/// @param name "viewer", "operator" or "admin".
/// @returns The role, or nullopt for anything else.
auto ParseRoleName(std::string_view name) -> std::optional<Role>;

/// One account.
struct UserRecord {
  /// Login name. See ValidUserName.
  std::string name;
  /// Role the account holds.
  Role role = Role::Viewer;
  /// Encoded argon2id hash. Never a password.
  std::string hash;
};

/// Errors raised reading or writing the account file.
enum class UserStoreError {
  /// The file does not exist. Not an error to the UI: it means no
  /// account has been created yet.
  NotFound,
  /// The file exists and could not be read.
  Unreadable,
  /// A line did not parse.
  Malformed,
  /// The file could not be written.
  WriteFailed,
  /// A name or role argument was invalid.
  BadArgument,
};

/// True for 1-32 characters of `[a-z0-9_.-]`, starting with a letter
/// or `_`. Deliberately narrower than a POSIX user name: it never
/// contains the `:` separator, whitespace or anything a log line
/// would need quoting for.
/// @param name Candidate login name.
auto ValidUserName(std::string_view name) -> bool;

/// Parse the account file's contents.
/// @param text File contents.
/// @returns Records in file order, or Malformed naming the line.
auto ParseUsers(std::string_view text)
    -> std::expected<std::vector<UserRecord>, Error<UserStoreError>>;

/// Serialise records in the file format, with a header comment.
/// @param users Records to write.
/// @returns File contents.
auto SerializeUsers(const std::vector<UserRecord> &users) -> std::string;

/// Add `rec`, or replace the account of the same name.
/// @param users Records, edited in place.
/// @param rec Record to insert.
/// @returns true if an existing account was replaced.
auto UpsertUser(std::vector<UserRecord> &users, UserRecord rec) -> bool;

/// Remove the account called `name`.
/// @param users Records, edited in place.
/// @param name Login name.
/// @returns true if an account was removed.
auto RemoveUser(std::vector<UserRecord> &users, std::string_view name)
    -> bool;

/// Find an account by name.
/// @param users Records.
/// @param name Login name.
/// @returns Pointer into `users`, or nullptr.
auto FindUser(const std::vector<UserRecord> &users, std::string_view name)
    -> const UserRecord *;

/// Read and parse the account file.
/// @param path File path.
/// @returns Records, or NotFound / Unreadable / Malformed.
auto LoadUsersFile(const std::string &path)
    -> std::expected<std::vector<UserRecord>, Error<UserStoreError>>;

/// How WriteUsersFile sets ownership.
struct WriteOptions {
  /// File mode. 0640: the owner writes, the UI's group reads, nobody
  /// else sees the hashes.
  mode_t mode = 0640;
  /// Group to give the file, or nullopt to leave the creating
  /// process's. Applied with fchown, which only root may do for a
  /// group it is not in.
  std::optional<gid_t> group;
};

/// Write the account file atomically: a temporary file in the same
/// directory, created with `opts.mode`, fsynced, then renamed over
/// `path`. A reader never sees half a file, and there is no moment
/// at which the hashes sit in a file with a wider mode.
/// @param path Destination.
/// @param users Records to write.
/// @param opts Mode and group.
/// @returns void, or WriteFailed with the errno text.
auto WriteUsersFile(const std::string &path,
                    const std::vector<UserRecord> &users,
                    const WriteOptions &opts = WriteOptions{})
    -> std::expected<void, Error<UserStoreError>>;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_USER_STORE_H_
