#include "brace_executable_fixture.hpp"

#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace brace::integration {

namespace {

// Common compiler names CMake looks for when CXX is unset.
constexpr std::array compiler_names{"c++", "g++", "clang++", "cl"};

// The LLVM major version brace's templates are formatted and linted with, and the one CI pins.
constexpr int expected_llvm_major = 22;

// The major version in `--version` output such as "Ubuntu clang-format version 18.1.3" or
// "LLVM version 22.1.6", or nothing when no "version <number>" appears.
std::optional<int> llvm_major_version(std::string_view version_output) {
    constexpr std::string_view marker = "version ";
    const std::size_t at = version_output.find(marker);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view rest = version_output.substr(at + marker.size());
    int major = 0;
    const std::from_chars_result parsed =
        std::from_chars(rest.data(), rest.data() + rest.size(), major);
    if (parsed.ec != std::errc{}) {
        return std::nullopt;
    }
    return major;
}

} // namespace

void BraceExecutable::SetUp() {
    if (const std::optional<std::string> reason = missing_build_tool()) {
        GTEST_SKIP() << *reason;
    }
}

CapturedOutput BraceExecutable::run_brace(const std::vector<std::string>& args,
                                          const std::filesystem::path& cwd,
                                          const EnvironmentOverrides& env) {
    return run(BRACE_EXE, args, cwd, env);
}

CapturedOutput BraceExecutable::run(std::string_view program, const std::vector<std::string>& args,
                                    const std::filesystem::path& cwd,
                                    const EnvironmentOverrides& env,
                                    const std::vector<std::string>& unset_env) {
    Command command;
    command.program = std::string(program);
    command.args = args;
    command.working_dir = cwd;
    command.env = env;
    command.unset_env = unset_env;
    return runner_.capture(command);
}

CapturedOutput BraceExecutable::configure(const std::filesystem::path& root,
                                          std::string_view preset) {
    return run("cmake",
               {"--preset", std::string(preset),
                "-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=" BRACE_GTEST_SOURCE_DIR},
               root);
}

std::optional<std::string> BraceExecutable::unusable_llvm_tool(std::string_view name,
                                                               std::string_view override_variable) {
    const std::string program = tool_name_with_override(env_, name, override_variable);
    if (!has_tool(program)) {
        return std::string(name) + " not found; set " + std::string(override_variable) +
               " or add it to PATH";
    }
    const std::optional<int> major =
        llvm_major_version(run(program, {"--version"}, scratch()).output);
    if (major == expected_llvm_major) {
        return std::nullopt;
    }
    const std::string found =
        major ? "is LLVM " + std::to_string(*major) : "does not report an LLVM version";
    return program + " " + found + "; generated files are checked against LLVM " +
           std::to_string(expected_llvm_major) + " output, so set " +
           std::string(override_variable) + " to a " + std::string(name) + " " +
           std::to_string(expected_llvm_major);
}

bool BraceExecutable::has_tool(std::string_view name) const {
    return tools_.find(name).has_value();
}

std::optional<std::string> BraceExecutable::missing_build_tool() const {
    const std::optional<std::string> cxx = env_.get("CXX");
    const bool has_compiler = (cxx && !cxx->empty()) ||
                              std::any_of(compiler_names.begin(), compiler_names.end(),
                                          [this](std::string_view name) { return has_tool(name); });
    if (!has_compiler) {
        return "no C++ compiler found: none of c++, g++, clang++ or cl is on PATH and CXX is unset";
    }
    if (!has_tool("ninja")) {
        return "Ninja not found on PATH; the generated presets build with Ninja";
    }
    return std::nullopt;
}

::testing::AssertionResult succeeded(const CapturedOutput& result) {
    if (result.exit_code == 0) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "exited with " << result.exit_code << ", output:\n"
                                         << result.output;
}

bool contains(std::string_view text, std::string_view part) noexcept {
    return text.find(part) != std::string_view::npos;
}

bool all_tests_passed(std::string_view output, int count) {
    const std::string total = std::to_string(count);
    return contains(output, "100% tests passed, 0 tests failed out of " + total) ||
           contains(output, "100% tests passed out of " + total);
}

std::string_view first_line(std::string_view text) noexcept {
    return text.substr(0, text.find_first_of("\r\n"));
}

} // namespace brace::integration
