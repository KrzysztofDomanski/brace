#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace::integration {

using EnvironmentOverrides = std::vector<std::pair<std::string, std::string>>;

// Runs the built brace executable, and the tools a user would run next to it, in a fresh folder
// under the system temp directory. The folder is removed after each test, passed or failed.
// SetUp skips the test when the host has no C++ compiler or no Ninja, since no generated
// workspace could build there.
class BraceExecutable : public ::testing::Test {
protected:
    void SetUp() override;

    [[nodiscard]] const std::filesystem::path& scratch() const noexcept { return scratch_.path(); }

    // brace with `args`, started in `cwd`, with stdout and stderr merged.
    [[nodiscard]] CapturedOutput run_brace(const std::vector<std::string>& args,
                                           const std::filesystem::path& cwd,
                                           const EnvironmentOverrides& env = {});
    // A program on PATH, started in `cwd`, without the variables named in `unset_env`.
    [[nodiscard]] CapturedOutput run(std::string_view program, const std::vector<std::string>& args,
                                     const std::filesystem::path& cwd,
                                     const EnvironmentOverrides& env = {},
                                     const std::vector<std::string>& unset_env = {});
    // `cmake --preset <preset>` in the workspace, with GoogleTest taken from brace's own build so
    // nothing is downloaded. brace commands run afterwards find this cache and do not configure.
    [[nodiscard]] CapturedOutput configure(const std::filesystem::path& root,
                                           std::string_view preset);

    // Why a scenario that compares generated files with LLVM 22 output cannot use the LLVM tool
    // brace would pick, or nothing when it can. brace picks the program named by
    // `override_variable` when that is set, otherwise `name` on PATH. Another major version
    // formats and lints the same code differently, so the scenario skips instead of passing or
    // failing with whatever version the host has. CI installs LLVM 22 on one Linux job.
    [[nodiscard]] std::optional<std::string> unusable_llvm_tool(std::string_view name,
                                                                std::string_view override_variable);
    [[nodiscard]] bool has_tool(std::string_view name) const;

private:
    // Why no generated workspace can build on this host, or nothing when one can.
    [[nodiscard]] std::optional<std::string> missing_build_tool() const;

    TempDir scratch_;
    SystemEnvironment env_;
    PathToolFinder tools_{env_, detect_host().os};
    SystemProcessRunner runner_{tools_};
};

// Passes when the child exited with 0; otherwise fails showing its exit code and output.
[[nodiscard]] ::testing::AssertionResult succeeded(const CapturedOutput& result);

[[nodiscard]] bool contains(std::string_view text, std::string_view part) noexcept;

// Whether ctest's summary says all `count` tests passed. The ctest on the GitHub Windows runner
// leaves ", 0 tests failed" out of the line, so both forms count.
[[nodiscard]] bool all_tests_passed(std::string_view output, int count);

// `text` up to its first line break, or all of it when there is none.
[[nodiscard]] std::string_view first_line(std::string_view text) noexcept;

} // namespace brace::integration
