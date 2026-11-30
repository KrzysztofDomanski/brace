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

// True for a name made only of ASCII letters, digits, `_` and `-`: the rule for preset and
// profile names. A preset name becomes a folder under build/, which `brace clean` deletes, so
// nothing else is accepted.
[[nodiscard]] bool is_preset_name(std::string_view name) noexcept;

// True for a name Windows opens as a device in any folder, such as `nul`, `COM1` or `con.txt`:
// the part before the first dot, without its trailing spaces and in any case, is a device name.
[[nodiscard]] bool is_windows_device_name(std::string_view name);

// The name as a C++ identifier: hyphens become underscores ("my-app" -> "my_app").
[[nodiscard]] std::string cpp_identifier(std::string_view name);

// The identifier in upper case, for macros and CMake options ("my-app" -> "MY_APP").
[[nodiscard]] std::string macro_prefix(std::string_view name);

} // namespace brace
