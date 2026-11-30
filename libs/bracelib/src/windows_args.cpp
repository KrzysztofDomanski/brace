#include "bracelib/windows_args.hpp"

#include <cstddef>

namespace brace {

// Only space and tab split arguments. The other characters are quoted so that display_command,
// which uses this rule too, prints them inside visible argument boundaries.
bool needs_windows_quotes(std::string_view argument) noexcept {
    return argument.empty() || argument.find_first_of(" \t\n\v\r\"") != std::string_view::npos;
}

std::string quote_windows_argument(std::string_view argument) {
    if (!needs_windows_quotes(argument)) {
        return std::string(argument);
    }
    std::string quoted = "\"";
    std::size_t pending_backslashes = 0;
    for (const char c : argument) {
        if (c == '\\') {
            ++pending_backslashes;
            continue;
        }
        if (c == '"') {
            // 2n backslashes plus \" read back as n backslashes and a literal quote.
            quoted.append((pending_backslashes * 2) + 1, '\\');
        } else {
            quoted.append(pending_backslashes, '\\');
        }
        pending_backslashes = 0;
        quoted += c;
    }
    // Doubled so the closing quote ends the argument instead of being read as a literal quote.
    quoted.append(pending_backslashes * 2, '\\');
    quoted += '"';
    return quoted;
}

std::string join_windows_command_line(const std::vector<std::string>& arguments) {
    std::string line;
    for (const std::string& argument : arguments) {
        if (!line.empty()) {
            line += ' ';
        }
        line += quote_windows_argument(argument);
    }
    return line;
}

} // namespace brace
