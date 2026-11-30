#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

inline constexpr std::string_view members_begin_marker = "# brace:members:begin";
inline constexpr std::string_view members_end_marker = "# brace:members:end";

struct BlockEntry {
    std::string path; // relative to the workspace root, forward slashes, e.g. "libs/core"
    bool is_library = false;
};

// Inserts `add_subdirectory(<path>)` into the block between the marker lines of the root
// CMakeLists.txt, so libraries come before the apps that link them. A library goes after the
// last line in the block that adds a library (one of `library_paths`), or at the top of the
// block; an app goes at the end. Other lines in the block stay where they are. The inserted line
// has no indentation and uses the line ending of the begin marker line.
// Markers are matched as whole lines, ignoring surrounding whitespace. Throws Error when a marker
// is missing or repeated, when the end marker comes first, or when the block already adds `path`.
[[nodiscard]] std::string add_member_to_block(std::string_view cmake_text, const BlockEntry& entry,
                                              const std::vector<std::string>& library_paths);

// The examples a member's CMakeLists.txt adds with `brace_add_example(<member> <example> ...)`, in
// file order. Nothing when a call cannot be read without running CMake: its member and example
// are not both plain words on the line that opens the call.
[[nodiscard]] std::optional<std::vector<std::string>> declared_examples(std::string_view cmake_text,
                                                                        std::string_view member);

} // namespace brace
