#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/host.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

// Finds external programs (cmake, git, clang-format...). Commands take it by reference so tests
// can say which tools exist without touching PATH.
class ToolFinder {
public:
    virtual ~ToolFinder() = default;

    // The absolute path of the program, or nothing when it is not installed. An absolute `name`
    // is returned as it is when it exists. Otherwise only absolute PATH entries are searched,
    // never the current directory or relative or empty entries, so a checkout cannot plant its
    // own `cmake`. On Windows only `.exe` and `.com` files are found.
    [[nodiscard]] virtual std::optional<std::filesystem::path>
    find(std::string_view name) const = 0;

protected:
    ToolFinder() = default;
    ToolFinder(const ToolFinder&) = default;
    ToolFinder(ToolFinder&&) = default;
    ToolFinder& operator=(const ToolFinder&) = default;
    ToolFinder& operator=(ToolFinder&&) = default;
};

// Searches the PATH of the given environment. On Windows a name without `.exe` or `.com` is tried
// with the extensions PATHEXT lists, keeping only `.exe` and `.com` (both when PATHEXT names
// neither); an absolute name without one of those extensions is tried the same way. On other
// systems a file is found only when it has an execute permission bit. A name that contains a
// directory separator but is not absolute is never found, since it would depend on the current
// directory.
class PathToolFinder final : public ToolFinder {
public:
    PathToolFinder(const Environment& env, HostOs os) noexcept : env_(&env), os_(os) {}

    [[nodiscard]] std::optional<std::filesystem::path> find(std::string_view name) const override;

private:
    const Environment* env_;
    HostOs os_;
};

// True for a program name with no folder part, such as `cmake`: the only kind of name looked up
// on PATH. False for absolute and relative paths and for text that is not valid UTF-8.
[[nodiscard]] bool is_bare_program_name(std::string_view name);

// The program to look for: the value of `override_variable` when it is set and not empty (an
// absolute path or another program name), otherwise `default_name`. This is how
// BRACE_CLANG_FORMAT and BRACE_CLANG_TIDY replace the clang-format and clang-tidy on PATH.
[[nodiscard]] std::string tool_name_with_override(const Environment& env,
                                                  std::string_view default_name,
                                                  std::string_view override_variable);

// The program's path. Throws Error "<name> not found; <install_hint>" when it is missing, so
// `install_hint` says what to install or set, in lower case without a trailing period.
[[nodiscard]] std::filesystem::path require_tool(const ToolFinder& tools, std::string_view name,
                                                 std::string_view install_hint);

} // namespace brace
