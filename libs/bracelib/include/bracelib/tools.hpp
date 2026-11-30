#pragma once

#include <filesystem>
#include <optional>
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

} // namespace brace
