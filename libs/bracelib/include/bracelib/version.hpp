#pragma once

#include <string_view>

namespace brace {

// The brace release version, taken from project(VERSION) in the root CMakeLists.txt.
[[nodiscard]] std::string_view version() noexcept;

} // namespace brace
