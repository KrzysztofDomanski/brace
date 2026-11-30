#pragma once

#include "bracelib/member.hpp"
#include "bracelib/template_render.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// A file to create, relative to the workspace root.
struct GeneratedFile {
    std::filesystem::path relative_path;
    std::string content;
};

using FileSet = std::vector<GeneratedFile>;

// What `brace new` and `brace init` know about the workspace they create.
struct WorkspaceSpec {
    std::string name;
    int cxx_std = 20; // 17, 20 or 23
    bool with_ci = true;
};

// The root files plus the first member's files. Root brace.toml and CMakeLists.txt already list
// the member. Throws UsageError for a name or dep that fails validate_name, and Error for a C++
// standard other than 17, 20 or 23, or a member path that is not relative or uses characters other
// than letters, digits, `_`, `-` and `/` (it is written into CMakeLists.txt and brace.toml without
// quoting). Pure: reads only the embedded templates.
[[nodiscard]] FileSet generate_workspace(const WorkspaceSpec& spec, const Member& first_member);

// The files of one member, with paths under member.path. Each dep becomes `<ws>::<dep>` in a
// target_link_libraries() line: on the library itself, or on an app's `<name>_core` target so the
// app's tests see the dependency too (design D1). Throws UsageError for a name or dep that fails
// validate_name, and Error for a member path that is empty, absolute, or uses `.` or `..`.
[[nodiscard]] FileSet generate_member(std::string_view workspace_name, const Member& member);

// The member path as written, unquoted, into the root CMakeLists.txt and brace.toml. Throws Error
// unless it is relative and uses only letters, digits, `_`, `-` and single `/` separators.
[[nodiscard]] std::string cmake_member_path(const std::filesystem::path& member_path);

// WS, WS_UPPER and STD for the workspace templates. Validates the name as generate_workspace does.
[[nodiscard]] TemplateVars workspace_vars(const WorkspaceSpec& spec);

// WS, NAME, NAME_ID, NAME_UPPER, LINK_DEPS and, for libraries, LIB_TYPE. Validates the names and
// deps as generate_member does.
[[nodiscard]] TemplateVars member_vars(std::string_view workspace_name, const Member& member);

} // namespace brace
