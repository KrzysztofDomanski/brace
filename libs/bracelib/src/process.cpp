#include "bracelib/process.hpp"

#include <string_view>

namespace brace {

namespace {

bool needs_quotes(std::string_view argument) noexcept {
    return argument.empty() || argument.find_first_of(" \t\n\r\"") != std::string_view::npos;
}

std::string display_argument(std::string_view argument) {
    if (!needs_quotes(argument)) {
        return std::string(argument);
    }
    std::string quoted = "\"";
    for (const char c : argument) {
        if (c == '"') {
            quoted += '\\';
        }
        quoted += c;
    }
    quoted += '"';
    return quoted;
}

} // namespace

std::string display_command(const Command& command) {
    std::string line = display_argument(command.program);
    for (const std::string& argument : command.args) {
        line += ' ';
        line += display_argument(argument);
    }
    return line;
}

} // namespace brace
