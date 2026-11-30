#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace brace {

// brace's own environment as `NAME=value` strings, in the order the OS keeps them.
[[nodiscard]] std::vector<std::string_view> process_environment();

// The name part of a `NAME=value` entry.
[[nodiscard]] std::string_view variable_name(std::string_view entry) noexcept;

} // namespace brace
