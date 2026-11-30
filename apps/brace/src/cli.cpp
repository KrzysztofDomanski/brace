#include "brace/cli.hpp"

#include "bracelib/version.hpp"

#include <CLI/CLI.hpp>

#include <string>

namespace brace::cli {

namespace {

constexpr int exit_usage_error = 2;

} // namespace

int run(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
    CLI::App app{"Create and drive CMake C++ workspaces, the way cargo does for Rust.", "brace"};
    app.set_version_flag("--version", std::string{version()});
    app.require_subcommand(0, 1);

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
        const int code = app.exit(error, out, err);
        return code == 0 ? 0 : exit_usage_error;
    }
    out << app.help();
    return 0;
}

} // namespace brace::cli
