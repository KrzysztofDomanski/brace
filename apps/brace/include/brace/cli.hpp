#pragma once

#include <ostream>

namespace brace::cli {

// Parses the command line and runs the selected command.
// Returns the process exit code: 0 success, 1 failure, 2 usage error.
[[nodiscard]] int run(int argc, const char* const* argv, std::ostream& out, std::ostream& err);

} // namespace brace::cli
