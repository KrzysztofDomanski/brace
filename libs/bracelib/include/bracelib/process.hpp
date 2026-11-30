#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace brace {

// A child process to start: the program and its arguments as a vector, never a shell line.
struct Command {
    std::string program; // "cmake", or an absolute path
    std::vector<std::string> args;
    std::filesystem::path working_dir;                    // empty: inherit
    std::vector<std::pair<std::string, std::string>> env; // set or override for the child only
};

// The command as one line for people to read, e.g. "cmake --build --preset dev". Arguments that
// are empty or contain whitespace or quotes are wrapped in double quotes, with inner quotes
// escaped. For display only: the process runner never parses this string.
[[nodiscard]] std::string display_command(const Command& command);

} // namespace brace
