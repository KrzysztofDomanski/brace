#pragma once

#include "bracelib/context.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/member.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

// Steps that `new`, `init` and `add` share.

// `path` as the user should see it: relative to the current folder when it is below it,
// otherwise absolute, with forward slashes.
[[nodiscard]] std::string shown_path(const Context& ctx, const std::filesystem::path& path);

// "the current folder", or "folder `<shown_path>`", to start a message about `folder`.
[[nodiscard]] std::string described_folder(const Context& ctx, const std::filesystem::path& folder);

// `path` made absolute against the current folder, normalized, without a trailing separator.
[[nodiscard]] std::filesystem::path absolute_from_cwd(const Context& ctx,
                                                      const std::filesystem::path& path);

// True for a folder with nothing in it. False when it cannot be listed.
[[nodiscard]] bool is_empty_folder(const std::filesystem::path& folder);

// The root of the workspace that `folder` lies inside, not counting `folder` itself, or nothing.
[[nodiscard]] std::optional<std::filesystem::path>
enclosing_workspace_root(const std::filesystem::path& folder);

// Commits the transaction, or with --dry-run prints "would create <path>" and "would update
// <path>" for each planned write and leaves the disk alone. `root` is the transaction's root.
void write_or_show_plan(Context& ctx, FileTransaction& transaction,
                        const std::filesystem::path& root);

// The first member of a new workspace: named like the workspace, at its default path.
[[nodiscard]] Member first_member(std::string_view workspace_name, MemberKind kind);

// The cargo-style "Created app `demo` in workspace `demo`" line, then the commands to try next.
// `folder_to_enter` is empty when the workspace is the current folder.
void report_created_workspace(Context& ctx, const Member& member, std::string_view workspace_name,
                              const std::string& folder_to_enter);

} // namespace brace
