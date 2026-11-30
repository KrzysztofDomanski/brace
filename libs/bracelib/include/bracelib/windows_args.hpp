#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace brace {

// Windows passes a child one command-line string, which the child's C runtime splits back into
// argv. These functions build that string so every MSVCRT-compatible program (and
// CommandLineToArgvW) sees exactly the arguments brace was given. Pure string code, compiled on
// every platform so its tests run everywhere.

// True when the argument is empty or contains a space, tab, newline, vertical tab, carriage
// return or double quote. display_command quotes by the same rule.
[[nodiscard]] bool needs_windows_quotes(std::string_view argument) noexcept;

// The argument as it must appear on the command line, wrapped in double quotes when
// needs_windows_quotes says so. Inside quotes, backslashes are doubled where they precede a quote
// or the closing quote, and each quote is escaped with a backslash; other backslashes stay as they
// are.
[[nodiscard]] std::string quote_windows_argument(std::string_view argument);

// The quoted arguments joined with single spaces. The first argument is the program path. It is
// quoted the same way, which is safe because a Windows file path never contains a double quote
// or ends in a backslash.
[[nodiscard]] std::string join_windows_command_line(const std::vector<std::string>& arguments);

} // namespace brace
