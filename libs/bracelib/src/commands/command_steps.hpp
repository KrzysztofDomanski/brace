#pragma once

#include "bracelib/context.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// Steps that several commands share.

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
// A broken brace.toml above `folder` counts only when it has a `[workspace]` header line.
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

// The program to run for an LLVM tool that `variable` can replace, such as clang-format and
// BRACE_CLANG_FORMAT. Throws Error when it cannot be found, with a hint that fits whether the
// variable is set.
[[nodiscard]] std::string require_llvm_tool(const Context& ctx, std::string_view tool,
                                            std::string_view variable);

// Runs `base` once per batch of `files`, each batch appended to its arguments and kept under the
// command-line limit. Every batch runs; returns the first non-zero exit code, or 0.
[[nodiscard]] int run_in_batches(Context& ctx, const Command& base,
                                 const std::vector<std::string>& files);

} // namespace brace
