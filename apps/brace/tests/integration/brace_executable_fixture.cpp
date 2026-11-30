#include "brace_executable_fixture.hpp"

#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brace::integration {

namespace {

// Common compiler names CMake looks for when CXX is unset.
constexpr std::array compiler_names{"c++", "g++", "clang++", "cl"};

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
                                    const EnvironmentOverrides& env) {
    Command command;
    command.program = std::string(program);
    command.args = args;
    command.working_dir = cwd;
    command.env = env;
    return runner_.capture(command);
}

CapturedOutput BraceExecutable::configure(const std::filesystem::path& root,
                                          std::string_view preset) {
    return run("cmake",
               {"--preset", std::string(preset),
                "-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=" BRACE_GTEST_SOURCE_DIR},
               root);
}

bool BraceExecutable::has_tool(std::string_view name, std::string_view override_variable) const {
    return tools_.find(tool_name_with_override(env_, name, override_variable)).has_value();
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

std::string_view first_line(std::string_view text) noexcept {
    return text.substr(0, text.find_first_of("\r\n"));
}

} // namespace brace::integration
