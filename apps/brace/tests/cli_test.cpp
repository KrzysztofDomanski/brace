#include "brace/cli.hpp"
#include "bracelib/version.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

namespace {

struct CliResult {
    int exit_code;
    std::string out;
    std::string err;
};

CliResult run_cli(std::vector<const char*> args) {
    args.insert(args.begin(), "brace");
    std::ostringstream out;
    std::ostringstream err;
    const int code = brace::cli::run(static_cast<int>(args.size()), args.data(), out, err);
    return {code, out.str(), err.str()};
}

} // namespace

TEST(Cli, VersionFlagPrintsVersion) {
    const CliResult result = run_cli({"--version"});

    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.out.find(std::string{brace::version()}), std::string::npos);
}

TEST(Cli, HelpFlagListsOptions) {
    const CliResult result = run_cli({"--help"});

    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.out.find("--version"), std::string::npos);
}

TEST(Cli, UnknownOptionIsUsageError) {
    const CliResult result = run_cli({"--no-such-flag"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_FALSE(result.err.empty());
}
