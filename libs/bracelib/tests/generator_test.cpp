#include "bracelib/embedded_templates.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/member.hpp"
#include "bracelib/names.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {
namespace {

Member make_member(std::string name, MemberKind kind, std::string path,
                   std::vector<std::string> deps = {}) {
    return Member{
        .name = std::move(name), .kind = kind, .path = std::move(path), .deps = std::move(deps)};
}

const Member demo_app = make_member("demo", MemberKind::app, "apps/demo");

std::vector<std::string> sorted_paths(const FileSet& files) {
    std::vector<std::string> paths;
    for (const GeneratedFile& file : files) {
        paths.push_back(file.relative_path.generic_string());
    }
    std::ranges::sort(paths);
    return paths;
}

const std::string& content_of(const FileSet& files, std::string_view path) {
    const auto found = std::ranges::find_if(files, [&](const GeneratedFile& file) {
        return file.relative_path.generic_string() == path;
    });
    if (found == files.end()) {
        throw std::runtime_error("no generated file " + std::string(path));
    }
    return found->content;
}

const std::vector<std::string> root_files{
    ".clang-format",
    ".clang-tidy",
    ".editorconfig",
    ".github/workflows/ci.yml",
    ".gitignore",
    "CMakeLists.txt",
    "CMakePresets.json",
    "README.md",
    "brace.toml",
    "cmake/BraceMember.cmake",
    "cmake/CompilerWarnings.cmake",
    "cmake/Coverage.cmake",
    "cmake/Packaging.cmake",
    "cmake/Sanitizers.cmake",
};

std::vector<std::string> with_root_files(std::vector<std::string> member_files) {
    member_files.insert(member_files.end(), root_files.begin(), root_files.end());
    std::ranges::sort(member_files);
    return member_files;
}

TEST(GenerateWorkspace, AppWorkspaceHasTheSpecLayout) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    EXPECT_EQ(sorted_paths(files), with_root_files({
                                       "apps/demo/CMakeLists.txt",
                                       "apps/demo/brace.toml",
                                       "apps/demo/include/demo/greet.hpp",
                                       "apps/demo/src/greet.cpp",
                                       "apps/demo/src/main.cpp",
                                       "apps/demo/tests/CMakeLists.txt",
                                       "apps/demo/tests/greet_test.cpp",
                                   }));
}

TEST(GenerateWorkspace, StaticWorkspaceHasTheSpecLayout) {
    const Member mathkit = make_member("mathkit", MemberKind::static_library, "libs/mathkit");

    const FileSet files = generate_workspace({.name = "mathkit"}, mathkit);

    EXPECT_EQ(sorted_paths(files), with_root_files({
                                       "libs/mathkit/CMakeLists.txt",
                                       "libs/mathkit/brace.toml",
                                       "libs/mathkit/examples/basic.cpp",
                                       "libs/mathkit/include/mathkit/mathkit.hpp",
                                       "libs/mathkit/src/mathkit.cpp",
                                       "libs/mathkit/tests/CMakeLists.txt",
                                       "libs/mathkit/tests/mathkit_test.cpp",
                                   }));
}

TEST(GenerateWorkspace, SharedWorkspaceHasTheSpecLayout) {
    const Member plug = make_member("plug", MemberKind::shared_library, "libs/plug");

    const FileSet files = generate_workspace({.name = "plug"}, plug);

    EXPECT_EQ(sorted_paths(files), with_root_files({
                                       "libs/plug/CMakeLists.txt",
                                       "libs/plug/brace.toml",
                                       "libs/plug/examples/basic.cpp",
                                       "libs/plug/include/plug/plug.hpp",
                                       "libs/plug/src/plug.cpp",
                                       "libs/plug/tests/CMakeLists.txt",
                                       "libs/plug/tests/plug_test.cpp",
                                   }));
}

TEST(GenerateWorkspace, LeavesOutTheCiWorkflowWhenAsked) {
    const FileSet files = generate_workspace({.name = "demo", .with_ci = false}, demo_app);

    const std::vector<std::string> paths = sorted_paths(files);
    EXPECT_EQ(std::ranges::count(paths, ".github/workflows/ci.yml"), 0);
    EXPECT_EQ(std::ranges::count(paths, ".gitignore"), 1);
}

TEST(GenerateWorkspace, RootManifestListsTheFirstMember) {
    const FileSet files = generate_workspace({.name = "demo", .cxx_std = 17}, demo_app);

    EXPECT_EQ(content_of(files, "brace.toml"), R"([workspace]
name = "demo"
version = "0.1.0"
std = 17
members = ["apps/demo"]

[profile]
default = "dev"
)");
}

TEST(GenerateWorkspace, RootCMakeListsAddsTheFirstMemberBetweenTheMarkers) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& cmake = content_of(files, "CMakeLists.txt");
    EXPECT_NE(cmake.find("# brace:members:begin\nadd_subdirectory(apps/demo)\n"
                         "# brace:members:end\n"),
              std::string::npos);
}

TEST(GenerateWorkspace, RootCMakeListsSetsProjectStandardAndOptionPrefix) {
    const FileSet files = generate_workspace({.name = "demo-ws", .cxx_std = 23}, demo_app);

    const std::string& cmake = content_of(files, "CMakeLists.txt");
    EXPECT_NE(cmake.find("cmake_minimum_required(VERSION 3.25)\n"
                         "project(demo-ws VERSION 0.1.0 LANGUAGES CXX)\n\n"
                         "set(CMAKE_CXX_STANDARD 23)\n"),
              std::string::npos);
    EXPECT_NE(cmake.find("option(DEMO_WS_WARNINGS_AS_ERRORS "), std::string::npos);
    EXPECT_NE(cmake.find("googletest-1.18.0.tar.gz"), std::string::npos);
    EXPECT_EQ(cmake.find("cli11"), std::string::npos);
}

TEST(GenerateWorkspace, PresetsUseTheWorkspaceOptionPrefix) {
    const FileSet files = generate_workspace({.name = "demo-ws"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"("DEMO_WS_SANITIZER": "address,undefined")"), std::string::npos);
    EXPECT_NE(presets.find(R"("DEMO_WS_WARNINGS_AS_ERRORS": "ON")"), std::string::npos);
    EXPECT_NE(presets.find(R"("DEMO_WS_COVERAGE": "ON")"), std::string::npos);
    EXPECT_EQ(presets.find("BRACE_"), std::string::npos);
}

TEST(GenerateWorkspace, PresetsHideHostSpecificConfigurePresets) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"(    {
      "name": "tsan",
      "displayName": "ThreadSanitizer",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "RelWithDebInfo",
        "DEMO_SANITIZER": "thread"
      },
      "condition": {
        "type": "notEquals",
        "lhs": "${hostSystemName}",
        "rhs": "Windows"
      }
    },)"),
              std::string::npos);
    EXPECT_NE(presets.find(R"(      "condition": {
        "type": "equals",
        "lhs": "${hostSystemName}",
        "rhs": "Linux"
      })"),
              std::string::npos);
}

TEST(GenerateWorkspace, PresetsHaveEveryProfileAndWorkflow) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"("version": 6)"), std::string::npos);
    EXPECT_NE(presets.find(R"("binaryDir": "${sourceDir}/build/${presetName}")"),
              std::string::npos);
    for (const std::string_view name :
         {"dev", "release", "dist", "asan", "tsan", "msan", "coverage", "ci"}) {
        // Each name appears in the configure, build and test presets.
        const std::string entry = R"("name": ")" + std::string(name) + R"(")";
        std::size_t count = 0;
        for (std::size_t at = presets.find(entry); at != std::string::npos;
             at = presets.find(entry, at + 1)) {
            ++count;
        }
        EXPECT_GE(count, 3U) << name;
    }
    EXPECT_NE(presets.find(R"("workflowPresets": [
    {
      "name": "dev",)"),
              std::string::npos);
    EXPECT_NE(presets.find(R"(    {
      "name": "ci",
      "steps": [)"),
              std::string::npos);
}

TEST(GenerateWorkspace, PresetsMapProfilesToBuildTypes) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"("name": "release",
      "displayName": "Optimised build with debug info",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "RelWithDebInfo")"),
              std::string::npos);
    EXPECT_NE(presets.find(R"("name": "dist",
      "displayName": "Optimised build for distribution",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Release")"),
              std::string::npos);
}

TEST(GenerateWorkspace, PackagingNamesTheWorkspace) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& packaging = content_of(files, "cmake/Packaging.cmake");
    EXPECT_NE(packaging.find(R"(set(CPACK_PACKAGE_VENDOR "demo maintainers"))"), std::string::npos);
    EXPECT_NE(packaging.find("include(CPack)"), std::string::npos);
}

TEST(GenerateWorkspace, RejectsAnUnsupportedStandard) {
    EXPECT_THROW(static_cast<void>(generate_workspace({.name = "demo", .cxx_std = 14}, demo_app)),
                 Error);
}

TEST(GenerateWorkspace, RejectsAMemberPathThatCMakeWouldSplit) {
    const Member spaced = make_member("demo", MemberKind::app, "my apps/demo");

    EXPECT_THROW(static_cast<void>(generate_workspace({.name = "demo"}, spaced)), Error);
}

TEST(GenerateWorkspace, RejectsAnInvalidWorkspaceName) {
    EXPECT_THROW(static_cast<void>(generate_workspace({.name = "my ws"}, demo_app)), UsageError);
}

TEST(GenerateWorkspace, RejectsAnEmptyMemberPath) {
    const Member pathless = make_member("demo", MemberKind::app, "");

    EXPECT_THROW(static_cast<void>(generate_workspace({.name = "demo"}, pathless)), Error);
}

TEST(GenerateMember, AppWithoutDepsHasNoLinkLine) {
    const FileSet files = generate_member("ws", demo_app);

    EXPECT_EQ(content_of(files, "apps/demo/CMakeLists.txt"), R"(brace_add_app(demo
    MAIN
        src/main.cpp
    SOURCES
        src/greet.cpp)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
)");
}

TEST(GenerateMember, AppLinksDepsToItsCoreTarget) {
    const Member server =
        make_member("server", MemberKind::app, "apps/server", {"core", "net-util"});

    const FileSet files = generate_member("ws", server);

    EXPECT_EQ(content_of(files, "apps/server/CMakeLists.txt"), R"(brace_add_app(server
    MAIN
        src/main.cpp
    SOURCES
        src/greet.cpp)
target_link_libraries(server_core PUBLIC ws::core ws::net-util)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
)");
}

TEST(GenerateMember, LibraryLinksDepsPublicly) {
    const Member core = make_member("core", MemberKind::static_library, "libs/core", {"base"});

    const FileSet files = generate_member("ws", core);

    EXPECT_EQ(content_of(files, "libs/core/CMakeLists.txt"), R"(brace_add_library(core STATIC
    SOURCES
        src/core.cpp)
target_link_libraries(core PUBLIC ws::base)

brace_add_example(core basic examples/basic.cpp)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
)");
}

TEST(GenerateMember, SharedLibraryUsesTheExportMacro) {
    const Member plug = make_member("my-plug", MemberKind::shared_library, "libs/my-plug");

    const FileSet files = generate_member("ws", plug);

    EXPECT_EQ(content_of(files, "libs/my-plug/include/my-plug/my-plug.hpp"), R"(#pragma once

#include "my-plug/my_plug_export.hpp"

namespace my_plug {

// Symbols are hidden by default. Mark each declaration that code outside the library uses with
// the export macro from the generated header, as below.

// The sum of two integers. A starting point to replace with the library's own API.
[[nodiscard]]
MY_PLUG_EXPORT int add(int lhs, int rhs);

} // namespace my_plug
)");
    EXPECT_NE(
        content_of(files, "libs/my-plug/CMakeLists.txt").find("brace_add_library(my-plug SHARED"),
        std::string::npos);
    EXPECT_NE(content_of(files, "libs/my-plug/brace.toml").find(R"(kind = "shared")"),
              std::string::npos);
}

TEST(GenerateMember, StaticLibraryTestsLinkTheExportedAlias) {
    const Member core = make_member("core", MemberKind::static_library, "libs/core");

    const FileSet files = generate_member("ws", core);

    EXPECT_EQ(content_of(files, "libs/core/tests/CMakeLists.txt"), R"(brace_add_tests(core
    SOURCES
        core_test.cpp
    LINK
        ws::core)
)");
}

TEST(GenerateMember, HyphenatedAppUsesIdentifiersInCode) {
    const Member app = make_member("my-app", MemberKind::app, "apps/my-app");

    const FileSet files = generate_member("ws", app);

    EXPECT_EQ(content_of(files, "apps/my-app/src/main.cpp"), R"(#include "my-app/greet.hpp"

#include <cstdio>
#include <exception>
#include <iostream>

namespace {

void print_greeting() {
    using my_app::greet;
    std::cout << greet("my-app") << '\n';
}

} // namespace

int main() {
    // clang-tidy's bugprone-exception-escape rejects a main() that can throw, so errors are
    // caught here and printed with C stdio, which does not throw.
    try {
        print_greeting();
        return 0;
    } catch (const std::exception& error) {
        std::fputs("error: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputs("\n", stderr);
        return 1;
    }
}
)");
    EXPECT_EQ(content_of(files, "apps/my-app/tests/greet_test.cpp"), R"(#include "my-app/greet.hpp"

#include <gtest/gtest.h>

using my_app::greet;

TEST(Greet, SaysHelloFromTheGivenName) {
    EXPECT_EQ(greet("brace"), "Hello from brace!");
}
)");
}

TEST(GenerateMember, RejectsADepThatWouldBreakOutOfTheCMakeCall) {
    const Member server =
        make_member("server", MemberKind::app, "apps/server", {"core)\nexecute_process(COMMAND x"});

    EXPECT_THROW(static_cast<void>(generate_member("ws", server)), UsageError);
}

// member_vars is public, so it validates deps itself rather than relying on generate_member.
TEST(MemberVars, RejectsAnInvalidDependencyName) {
    for (const std::string dep : {"core)", "", "1core", "core lib", "core\nx"}) {
        const Member server =
            make_member("server", MemberKind::static_library, "libs/server", {"core", dep});
        try {
            static_cast<void>(member_vars("ws", server));
            ADD_FAILURE() << "accepted dep `" << dep << "`";
        } catch (const UsageError& error) {
            EXPECT_NE(std::string_view(error.what()).find("dependency name"),
                      std::string_view::npos)
                << error.what();
        }
    }
}

TEST(MemberVars, AcceptsValidDependencyNames) {
    const Member server =
        make_member("server", MemberKind::static_library, "libs/server", {"core", "util-x", "a_b"});

    const TemplateVars vars = member_vars("ws", server);

    EXPECT_EQ(vars.at("LINK_DEPS"),
              "target_link_libraries(server PUBLIC ws::core ws::util-x ws::a_b)");
}

TEST(GenerateMember, RejectsAnInvalidMemberName) {
    const Member bad = make_member("1abc", MemberKind::static_library, "libs/1abc");

    EXPECT_THROW(static_cast<void>(generate_member("ws", bad)), UsageError);
}

TEST(GenerateMember, RejectsAnInvalidWorkspaceName) {
    EXPECT_THROW(static_cast<void>(generate_member("ws)", demo_app)), UsageError);
}

TEST(GenerateMember, RejectsAPathThatLeavesTheWorkspace) {
    for (const std::string path : {"../demo", "apps/../../demo", "./apps/demo", "/apps/demo", ""}) {
        const Member member = make_member("demo", MemberKind::app, path);

        EXPECT_THROW(static_cast<void>(generate_member("ws", member)), Error) << path;
    }
}

TEST(GenerateMember, AcceptsANestedRelativePath) {
    const Member member = make_member("demo", MemberKind::app, "apps/tools/demo");

    const FileSet files = generate_member("ws", member);

    EXPECT_EQ(content_of(files, "apps/tools/demo/brace.toml"), R"([package]
name = "demo"
kind = "app"
)");
}

TEST(GenerateMember, PutsFilesUnderTheMemberPath) {
    const Member core = make_member("core", MemberKind::static_library, "modules/core");

    const FileSet files = generate_member("ws", core);

    for (const std::string& path : sorted_paths(files)) {
        EXPECT_TRUE(path.starts_with("modules/core/")) << path;
    }
}

TEST(GenerateMember, ManifestNamesTheMemberAndKind) {
    const FileSet files = generate_member("ws", demo_app);

    EXPECT_EQ(content_of(files, "apps/demo/brace.toml"), R"([package]
name = "demo"
kind = "app"
)");
}

class EveryKind : public testing::TestWithParam<MemberKind> {};

TEST_P(EveryKind, LeavesNoTemplateVariableBehind) {
    const Member member = make_member("a-b", GetParam(), "x/a-b", {"dep"});

    const FileSet files = generate_workspace({.name = "ws"}, member);

    for (const GeneratedFile& file : files) {
        EXPECT_EQ(file.content.find("@@"), std::string::npos) << file.relative_path;
        EXPECT_EQ(file.relative_path.generic_string().find("@@"), std::string::npos);
        EXPECT_FALSE(file.content.empty()) << file.relative_path;
    }
}

INSTANTIATE_TEST_SUITE_P(Kinds, EveryKind,
                         testing::Values(MemberKind::app, MemberKind::static_library,
                                         MemberKind::shared_library),
                         [](const testing::TestParamInfo<MemberKind>& param_info) {
                             return std::string(kind_manifest_name(param_info.param));
                         });

TEST_P(EveryKind, FollowsTheGeneratedEditorConfig) {
    const Member member = make_member("demo", GetParam(), "x/demo", {"dep"});

    const FileSet files = generate_workspace({.name = "ws"}, member);

    for (const GeneratedFile& file : files) {
        const std::string& text = file.content;
        EXPECT_TRUE(text.ends_with('\n') && !text.ends_with("\n\n")) << file.relative_path;
        EXPECT_EQ(text.find('\t'), std::string::npos) << file.relative_path;
        EXPECT_EQ(text.find(" \n"), std::string::npos) << file.relative_path;
    }
}

// Every valid name must give C++ that `brace fmt --check` accepts on a fresh workspace (design
// 6.4). clang-format leaves #include lines alone, so only other lines must fit in 100 columns.
TEST_P(EveryKind, LongestValidNameKeepsCodeWithinTheColumnLimit) {
    const std::string name(max_name_length, 'a');
    const Member member = make_member(name, GetParam(), "x/" + name);
    constexpr std::size_t column_limit = 100;

    const FileSet files = generate_member("ws", member);

    for (const GeneratedFile& file : files) {
        const std::string extension = file.relative_path.extension().string();
        if (extension != ".cpp" && extension != ".hpp") {
            continue;
        }
        std::size_t start = 0;
        while (start < file.content.size()) {
            const std::size_t end = file.content.find('\n', start);
            const std::string_view line = std::string_view(file.content).substr(start, end - start);
            if (!line.starts_with("#include")) {
                EXPECT_LE(line.size(), column_limit)
                    << file.relative_path.filename() << ": " << line;
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
    }
}

TEST(GenerateWorkspace, PresetsHideCoverageOnWindows) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"(        "DEMO_COVERAGE": "ON"
      },
      "condition": {
        "type": "notEquals",
        "lhs": "${hostSystemName}",
        "rhs": "Windows"
      })"),
              std::string::npos);
}

TEST(GenerateWorkspace, MsanPresetIsLinuxOnlyAndUsesClang) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"(        "DEMO_SANITIZER": "memory",
        "CMAKE_CXX_COMPILER": "clang++"
      },
      "condition": {
        "type": "equals",
        "lhs": "${hostSystemName}",
        "rhs": "Linux"
      })"),
              std::string::npos);
}

TEST(GenerateWorkspace, CiPresetTurnsWarningsIntoErrors) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    EXPECT_NE(presets.find(R"("name": "ci",
      "displayName": "CI build with warnings as errors",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "RelWithDebInfo",
        "DEMO_WARNINGS_AS_ERRORS": "ON"
      })"),
              std::string::npos);
}

TEST(GenerateWorkspace, RootCMakeListsKeepsGoogleTestPinAndConfigPlaceholders) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& cmake = content_of(files, "CMakeLists.txt");
    EXPECT_NE(cmake.find("URL_HASH "
                         "SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5"),
              std::string::npos);
    EXPECT_NE(cmake.find("set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)"),
              std::string::npos);
    EXPECT_NE(cmake.find("brace_install_package()\ninclude(Packaging)\n"), std::string::npos);
}

TEST(GenerateWorkspace, CiWorkflowKeepsGitHubExpressions) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& workflow = content_of(files, ".github/workflows/ci.yml");
    EXPECT_NE(workflow.find("runs-on: ${{ matrix.os }}"), std::string::npos);
    EXPECT_NE(workflow.find("run: cmake --workflow --preset ci"), std::string::npos);
}

std::size_t count_of(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t at = text.find(needle); at != std::string_view::npos;
         at = text.find(needle, at + 1)) {
        ++count;
    }
    return count;
}

// A read-only token, and third-party code that a moved tag cannot change (design 6.5).
TEST(GenerateWorkspace, CiWorkflowUsesAReadOnlyTokenAndPinnedActions) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& workflow = content_of(files, ".github/workflows/ci.yml");
    EXPECT_NE(workflow.find("\npermissions:\n  contents: read\n"), std::string::npos);
    EXPECT_EQ(
        count_of(workflow,
                 R"(      - uses: actions/checkout@fbc6f3992d24b796d5a048ff273f7fcc4a7b6c09 # v5.1.0
        with:
          persist-credentials: false
)"),
        2U);
    EXPECT_EQ(
        count_of(workflow,
                 "uses: ilammy/msvc-dev-cmd@0b201ec74fa43914dc39ae48a89fd1d8cb592756 # v1.13.0\n"),
        1U);
    EXPECT_EQ(count_of(workflow, "uses: "), 3U);
}

// The text of one top-level array in CMakePresets.json, from its key to the next key.
std::string_view presets_section(std::string_view presets, std::string_view key) {
    const std::size_t begin = presets.find("\n  \"" + std::string(key) + "\": [");
    if (begin == std::string_view::npos) {
        throw std::runtime_error("no section " + std::string(key));
    }
    const std::size_t end = presets.find("\n  \"", begin + 1);
    return presets.substr(begin, end - begin);
}

TEST(GenerateWorkspace, PresetsHaveABuildAndTestPresetForEveryProfile) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& presets = content_of(files, "CMakePresets.json");
    const std::string_view build = presets_section(presets, "buildPresets");
    const std::string_view test = presets_section(presets, "testPresets");
    for (const std::string_view name :
         {"dev", "release", "dist", "asan", "tsan", "msan", "coverage", "ci"}) {
        const std::string entry = "\"name\": \"" + std::string(name) +
                                  "\",\n      \"configurePreset\": \"" + std::string(name) + "\"";
        EXPECT_EQ(count_of(build, entry), 1U) << name;
        EXPECT_EQ(count_of(test, entry), 1U) << name;
    }
    EXPECT_EQ(count_of(test, "\"outputOnFailure\": true"), 8U);
}

TEST(GenerateWorkspace, MemberTestsArePrefixedAndLabelledWithTheMemberName) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& helpers = content_of(files, "cmake/BraceMember.cmake");
    EXPECT_NE(helpers.find(R"(    gtest_discover_tests(${member}_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "${member}."
        PROPERTIES LABELS ${member})
)"),
              std::string::npos);
}

TEST(GenerateWorkspace, InstalledTargetsLookForLibrariesInTheInstalledLibFolder) {
    const FileSet files = generate_workspace({.name = "demo"}, demo_app);

    const std::string& helpers = content_of(files, "cmake/BraceMember.cmake");
    EXPECT_NE(helpers.find(R"(INSTALL_RPATH "${origin}/../${CMAKE_INSTALL_LIBDIR}")"),
              std::string::npos);
    EXPECT_NE(helpers.find(R"(set(origin "$ORIGIN"))"), std::string::npos);
    EXPECT_NE(helpers.find(R"(set(origin "@loader_path"))"), std::string::npos);
}

TEST(GenerateWorkspace, SharedLibraryWorkspaceLinksItsTestsToTheExportedAlias) {
    const Member plug = make_member("plug", MemberKind::shared_library, "libs/plug");

    const FileSet files = generate_workspace({.name = "ws"}, plug);

    EXPECT_EQ(content_of(files, "libs/plug/tests/CMakeLists.txt"), R"(brace_add_tests(plug
    SOURCES
        plug_test.cpp
    LINK
        ws::plug)
)");
    EXPECT_NE(content_of(files, "CMakeLists.txt").find("add_subdirectory(libs/plug)\n"),
              std::string::npos);
}

TEST(EmbeddedTemplates, AreSortedAndUseLineFeedsOnly) {
    const auto templates = embedded_templates();

    ASSERT_FALSE(templates.empty());
    EXPECT_TRUE(std::ranges::is_sorted(templates, {}, &EmbeddedFile::path));
    for (const EmbeddedFile& file : templates) {
        EXPECT_EQ(file.content.find('\r'), std::string_view::npos) << file.path;
    }
}

TEST(CMakeMemberPath, KeepsAPlainRelativePath) {
    EXPECT_EQ(cmake_member_path("tools/my-app_2"), "tools/my-app_2");
}

TEST(CMakeMemberPath, RejectsPathsCMakeWouldReadDifferently) {
    for (const std::string_view path :
         {"", "/abs", "libs/", "libs//core", "libs/my core", "libs/a;b", "libs/${x}"}) {
        EXPECT_THROW((void)cmake_member_path(std::string(path)), Error) << path;
    }
}

TEST(CMakeMemberPath, QuotesAtMost64BytesOfTheRejectedPath) {
    const std::string path = "libs/" + std::string(200, 'x') + " y";

    try {
        (void)cmake_member_path(path);
        FAIL() << "a path with a space accepted";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "member path `" + path.substr(0, 64) +
                      "...` must be relative and use only letters, digits, `_`, `-` and `/`");
    }
}

} // namespace
} // namespace brace
