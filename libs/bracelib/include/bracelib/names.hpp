#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace brace {

inline constexpr std::size_t max_name_length = 64;

// Checks a workspace or member name before it becomes a folder, CMake target or C++ identifier:
// [A-Za-z][A-Za-z0-9_-]*, at most 64 characters, not ending in `_` or `-`, no `__` once hyphens
// become underscores, not a C++ keyword, `std` or `main`, not a target name CMake or GoogleTest
// reserves, and not a Windows device name such as `nul`. The last two are compared without
// regard to case, since Windows and macOS file systems ignore it.
// `what` names the value in the message, e.g. "member name". Throws UsageError.
void validate_name(std::string_view name, std::string_view what);

// The name as a C++ identifier: hyphens become underscores ("my-app" -> "my_app").
[[nodiscard]] std::string cpp_identifier(std::string_view name);

// The identifier in upper case, for macros and CMake options ("my-app" -> "MY_APP").
[[nodiscard]] std::string macro_prefix(std::string_view name);

} // namespace brace
