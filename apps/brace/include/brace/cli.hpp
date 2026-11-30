#pragma once

#include "bracelib/console.hpp"
#include "bracelib/requests.hpp"

#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace brace::cli {

inline constexpr int exit_success = 0;
inline constexpr int exit_failure = 1;
inline constexpr int exit_usage_error = 2;

// A parsed command line: the global flags and the request for the chosen command.
struct Invocation {
    GlobalOptions globals;
    Request request;
};

// Either an invocation to run, or the exit code to return right away: 0 after --help or
// --version, 2 after a usage error.
struct ParseOutcome {
    std::optional<Invocation> invocation;
    int exit_code = exit_success;
};

// Parses `args` (the command line without the program name, as UTF-8). Help and the version go
// to `out`; a usage error is printed through `console` as one escaped `error:` line. Runs no
// command and touches no files.
[[nodiscard]] ParseOutcome parse_command_line(const std::vector<std::string>& args,
                                              std::ostream& out, Console& console);

// The composition root: parses `args`, builds the real services, runs the command and turns
// what it throws into an `error:` line. Returns the process exit code: 0 success, 1 failure,
// 2 usage error, or the exit code of the child process a command passed through.
[[nodiscard]] int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

} // namespace brace::cli
