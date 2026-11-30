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

// Like find_workspace_root, but only looks for a `[workspace]` header line, so a brace.toml that
// does not parse is passed over instead of stopping the walk. Links, other non-regular files and
// files over 1 MiB are passed over too. `brace new` and `brace init` use it to avoid creating a
// workspace inside another one without being blocked by an unrelated broken file. A brace.toml
// that cannot be opened or read throws Error, which stops `new` and `init`.
[[nodiscard]] std::optional<std::filesystem::path>
find_declared_workspace_root(const std::filesystem::path& start);

// Reads the root brace.toml and each member's brace.toml (name and kind). `name` and `members`
// are required; `std` defaults to 20 and [profile] `default` to "dev". Member paths must be
// relative, use `/`, contain no `.` or `..`, have no folder name ending in `.` or a space, and
// stay inside the root when links are followed; names are checked like the names users type.
// Every brace.toml, here and in find_workspace_root, must be a regular file (not a symbolic
// link) of at most 1 MiB. Errors are ManifestErrors that name files relative to the root, e.g.
// "brace.toml:4: libs/core/brace.toml not found; create it, or remove `libs/core` from members".
[[nodiscard]] Workspace load_workspace(const std::filesystem::path& root);

// find_workspace_root, then load_workspace. Throws Error "not inside a brace workspace ..." with
// the commands that create one when there is no root at or above `cwd`.
[[nodiscard]] Workspace require_workspace(const std::filesystem::path& cwd);

// Why `entry` cannot be a member folder of the workspace at `root`, or nothing when it can. These
// are the rules load_workspace applies to the members array: relative, `/`-separated, no `.` or
// `..`, no folder name starting with `-` or `@` or ending in `.` or a space, and inside the root
// once links are followed.
// `brace add --path` checks the same rules before it writes anything.
[[nodiscard]] std::optional<std::string> member_path_problem(const std::filesystem::path& root,
                                                             std::string_view entry);

// The text of `name` (brace.toml or CMakeLists.txt) in the workspace root, for `brace add` to
// edit. Like every brace.toml read, it refuses a symbolic link, anything that is not a regular
// file and a file over 1 MiB, so a hostile checkout cannot make brace read a device or a huge
// file. Throws Error.
[[nodiscard]] std::string read_root_file(const std::filesystem::path& root, std::string_view name);

// Throws UsageError "no member named `x`. Members: a, b".
[[nodiscard]] const Member& find_member(const Workspace& workspace, std::string_view name);

[[nodiscard]] std::vector<const Member*> app_members(const Workspace& workspace);

// What `brace run` starts: the member and the CMake target of its executable.
struct RunTarget {
    const Member* member = nullptr;
    std::string target;
};

// The app to run: the `-p` member, or the only app when there is one. With `example`, the
// example <member>_example_<example> of the `-p` library, or of the only library. Throws
// UsageError when the choice is ambiguous or names the wrong kind of member (listing the
// candidates), and Error when the workspace has no member of the kind needed.
[[nodiscard]] RunTarget select_run_target(const Workspace& workspace,
                                          const std::optional<std::string>& member,
                                          const std::optional<std::string>& example);

// For a failed build of `library`'s example `example`: a line saying that the library's
// CMakeLists.txt adds no example by that name, listing the ones it adds. Nothing when the file
// adds it, is not a regular file of at most 1 MiB, or has brace_add_example() calls that cannot be
// read without CMake. Examples added from a subfolder or with a plain add_executable() are not
// visible here, which is why brace says this only after the build has failed.
[[nodiscard]] std::optional<std::string> undeclared_example_note(const Workspace& workspace,
                                                                 const Member& library,
                                                                 std::string_view example);

} // namespace brace
