#pragma once

#include "bracelib/member.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

inline constexpr std::string_view manifest_file_name = "brace.toml";

struct Workspace {
    std::filesystem::path root; // absolute
    std::string name;
    std::string version;         // "0.1.0" when brace.toml does not say
    int cxx_std = 20;            // 17 | 20 | 23
    std::string default_profile; // "dev" when brace.toml does not say
    std::vector<Member> members; // in members-array order
};

// Walks from `start` up to the file system root and returns the first folder whose brace.toml
// has a [workspace] table. Member manifests (no [workspace]) are passed over. A brace.toml that
// fails to parse stops the walk with its ManifestError, which names the file by absolute path.
[[nodiscard]] std::optional<std::filesystem::path>
find_workspace_root(const std::filesystem::path& start);

// Reads the root brace.toml and each member's brace.toml (name and kind). `name` and `members`
// are required; `std` defaults to 20 and [profile] `default` to "dev". Member paths must be
// relative, use `/`, contain no `.` or `..`, have no folder name ending in `.` or a space, and
// stay inside the root when links are followed; names are checked like the names users type.
// Every brace.toml, here and in find_workspace_root, must be a regular file (not a symbolic
// link) of at most 1 MiB. Errors are ManifestErrors that name files relative to the root, e.g.
// "brace.toml:4: libs/core/brace.toml not found; create it, or remove `libs/core` from members".
[[nodiscard]] Workspace load_workspace(const std::filesystem::path& root);

// find_workspace_root, then load_workspace. Throws Error "not inside a brace workspace (no
// brace.toml with [workspace] found)" when there is no root above `cwd`.
[[nodiscard]] Workspace require_workspace(const std::filesystem::path& cwd);

// Throws UsageError "no member named `x`. Members: a, b".
[[nodiscard]] const Member& find_member(const Workspace& workspace, std::string_view name);

[[nodiscard]] std::vector<const Member*> app_members(const Workspace& workspace);

} // namespace brace
