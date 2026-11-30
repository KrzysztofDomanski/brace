#pragma once

namespace brace {

// True when stderr is a terminal that shows ANSI colour codes. On Windows this first turns on
// virtual terminal processing for the console, and answers false when the console refuses, so
// brace never prints raw escape codes into an old console window.
[[nodiscard]] bool prepare_stderr_for_color() noexcept;

} // namespace brace
