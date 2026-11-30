#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "support/fake_environment.hpp"
#include "support/fake_tool_finder.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

const brace::HostOs host_os = brace::detect_host().os;

bool is_windows_host() {
    return host_os == brace::HostOs::windows;
}

// A file that both modes accept as a program: on POSIX it gets execute permission.
fs::path create_program(const fs::path& directory, std::string_view file_name) {
    fs::create_directories(directory);
    const fs::path file = directory / file_name;
    std::ofstream(file, std::ios::binary) << "program";
    fs::permissions(file, fs::perms::owner_all, fs::perm_options::add);
    return file;
}

// The file name a program called `name` has on this host.
std::string host_program_name(std::string_view name) {
    return std::string(name) + (is_windows_host() ? ".exe" : "");
}

std::string path_list(const std::vector<fs::path>& directories, brace::HostOs os) {
    std::string list;
    for (const fs::path& directory : directories) {
        if (!list.empty()) {
            list += os == brace::HostOs::windows ? ';' : ':';
        }
        list += brace::utf8_from_path(directory);
    }
    return list;
}

// Makes `directory` the current directory until the guard ends, so a test can show that the
// current directory is never searched.
class CurrentDirectoryGuard final {
public:
    explicit CurrentDirectoryGuard(const fs::path& directory) : previous_(fs::current_path()) {
        fs::current_path(directory);
    }
    CurrentDirectoryGuard(const CurrentDirectoryGuard&) = delete;
    CurrentDirectoryGuard& operator=(const CurrentDirectoryGuard&) = delete;
    CurrentDirectoryGuard(CurrentDirectoryGuard&&) = delete;
    CurrentDirectoryGuard& operator=(CurrentDirectoryGuard&&) = delete;
    ~CurrentDirectoryGuard() {
        std::error_code ignored;
        fs::current_path(previous_, ignored);
    }

private:
    fs::path previous_;
};

TEST(PathToolFinder, FindsAToolInAPathDirectory) {
    const brace::TempDir temp;
    const fs::path tool = create_program(temp.path() / "bin", host_program_name("mytool"));
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "empty", temp.path() / "bin"}, host_os));
    const brace::PathToolFinder finder(env, host_os);

    const std::optional<fs::path> found = finder.find("mytool");

    ASSERT_TRUE(found.has_value());
    EXPECT_TRUE(fs::equivalent(*found, tool));
    EXPECT_TRUE(found->is_absolute());
}

TEST(PathToolFinder, ReturnsNothingWhenTheToolIsMissing) {
    const brace::TempDir temp;
    create_program(temp.path() / "bin", host_program_name("other"));
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "bin"}, host_os));
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("mytool"), std::nullopt);
}

TEST(PathToolFinder, ReturnsNothingWhenPathIsUnset) {
    const brace::FakeEnvironment env;
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("cmake"), std::nullopt);
}

TEST(PathToolFinder, TakesTheFirstMatchInPathOrder) {
    const brace::TempDir temp;
    const fs::path first = create_program(temp.path() / "first", host_program_name("mytool"));
    create_program(temp.path() / "second", host_program_name("mytool"));
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "first", temp.path() / "second"}, host_os));
    const brace::PathToolFinder finder(env, host_os);

    const std::optional<fs::path> found = finder.find("mytool");

    ASSERT_TRUE(found.has_value());
    EXPECT_TRUE(fs::equivalent(*found, first));
}

TEST(PathToolFinder, NeverSearchesTheCurrentDirectory) {
    const brace::TempDir temp;
    create_program(temp.path(), host_program_name("mytool"));
    create_program(temp.path() / "relative", host_program_name("mytool"));
    const CurrentDirectoryGuard in_temp(temp.path());
    const char separator = is_windows_host() ? ';' : ':';
    brace::FakeEnvironment env;
    env.set("PATH", std::string(".") + separator + separator + "relative");
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("mytool"), std::nullopt);
}

TEST(PathToolFinder, IgnoresARelativeNameWithAFolder) {
    const brace::TempDir temp;
    create_program(temp.path() / "bin" / "sub", host_program_name("mytool"));
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "bin"}, host_os));
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("sub/mytool"), std::nullopt);
}

TEST(PathToolFinder, ReturnsAnExistingAbsolutePathAsItIs) {
    const brace::TempDir temp;
    const fs::path tool = create_program(temp.path() / "llvm", host_program_name("clang-format"));
    const brace::FakeEnvironment env;
    const brace::PathToolFinder finder(env, host_os);

    const std::optional<fs::path> found = finder.find(brace::utf8_from_path(tool));

    EXPECT_EQ(found, tool);
}

TEST(PathToolFinder, ReturnsNothingForAMissingAbsolutePath) {
    const brace::TempDir temp;
    const brace::FakeEnvironment env;
    const brace::PathToolFinder finder(env, host_os);

    const std::optional<fs::path> found =
        finder.find(brace::utf8_from_path(temp.path() / host_program_name("missing")));

    EXPECT_EQ(found, std::nullopt);
}

TEST(PathToolFinder, ReturnsNothingForAnEmptyName) {
    brace::FakeEnvironment env;
    env.set("PATH", "/usr/bin");
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find(""), std::nullopt);
}

TEST(PathToolFinder, SkipsFilesWithoutExecutePermissionOnPosix) {
    if (is_windows_host()) {
        GTEST_SKIP() << "execute permission bits exist only on POSIX";
    }
    const brace::TempDir temp;
    const fs::path not_runnable = temp.path() / "bin" / "mytool";
    fs::create_directories(not_runnable.parent_path());
    std::ofstream(not_runnable, std::ios::binary) << "data";
    fs::permissions(not_runnable, fs::perms::owner_read | fs::perms::owner_write);
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "bin"}, brace::HostOs::linux));
    const brace::PathToolFinder finder(env, brace::HostOs::linux);

    EXPECT_EQ(finder.find("mytool"), std::nullopt);
}

// The Windows rules only depend on file names, so they are checked on every host.
class WindowsPathToolFinder : public ::testing::Test {
protected:
    [[nodiscard]] fs::path bin() const { return temp_.path() / "bin"; }

    [[nodiscard]] std::optional<fs::path> find(std::string_view name) {
        env_.set("PATH", path_list({bin()}, brace::HostOs::windows));
        const brace::PathToolFinder finder(env_, brace::HostOs::windows);
        return finder.find(name);
    }

    brace::TempDir temp_;
    brace::FakeEnvironment env_;
};

TEST_F(WindowsPathToolFinder, AddsExeToABareName) {
    const fs::path tool = create_program(bin(), "cmake.exe");

    EXPECT_EQ(find("cmake"), tool);
}

TEST_F(WindowsPathToolFinder, AcceptsANameThatAlreadyEndsInExeOrCom) {
    const fs::path exe = create_program(bin(), "cmake.exe");
    const fs::path com = create_program(bin(), "more.COM");

    EXPECT_EQ(find("cmake.exe"), exe);
    EXPECT_EQ(find("more.COM"), com);
}

TEST_F(WindowsPathToolFinder, NeverFindsBatchFiles) {
    create_program(bin(), "tool.bat");
    create_program(bin(), "tool.cmd");
    env_.set("PATHEXT", ".BAT;.CMD;.EXE;.COM");

    EXPECT_EQ(find("tool"), std::nullopt);
    EXPECT_EQ(find("tool.bat"), std::nullopt);
    EXPECT_EQ(find("tool.cmd"), std::nullopt);
}

TEST_F(WindowsPathToolFinder, NeverFindsAnAbsolutePathToABatchFile) {
    const fs::path batch = create_program(bin(), "tool.bat");

    EXPECT_EQ(find(brace::utf8_from_path(batch)), std::nullopt);
}

TEST_F(WindowsPathToolFinder, AddsExeToAnAbsolutePathWithoutIt) {
    const fs::path tool = create_program(bin(), "clang-format.exe");

    EXPECT_EQ(find(brace::utf8_from_path(bin() / "clang-format")), tool);
}

TEST_F(WindowsPathToolFinder, PrefersComOverExeByDefault) {
    const fs::path com = create_program(bin(), "tool.com");
    create_program(bin(), "tool.exe");

    EXPECT_EQ(find("tool"), com);
}

TEST_F(WindowsPathToolFinder, FollowsThePathextOrder) {
    create_program(bin(), "tool.com");
    const fs::path exe = create_program(bin(), "tool.exe");
    env_.set("PATHEXT", ".exe;.BAT;.Com");

    EXPECT_EQ(find("tool"), exe);
}

TEST_F(WindowsPathToolFinder, FallsBackToExeAndComWhenPathextHasNeither) {
    const fs::path exe = create_program(bin(), "tool.exe");
    create_program(bin(), "tool.bat");
    env_.set("PATHEXT", ".BAT;.CMD");

    EXPECT_EQ(find("tool"), exe);
}

TEST_F(WindowsPathToolFinder, AcceptsAQuotedPathEntry) {
    const fs::path tool = create_program(bin(), "ninja.exe");
    env_.set("PATH", "\"" + brace::utf8_from_path(bin()) + "\"");
    const brace::PathToolFinder finder(env_, brace::HostOs::windows);

    EXPECT_EQ(finder.find("ninja"), tool);
}

TEST_F(WindowsPathToolFinder, SkipsAFolderNamedLikeTheProgram) {
    fs::create_directories(bin() / "cmake.exe");

    EXPECT_EQ(find("cmake"), std::nullopt);
}

TEST_F(WindowsPathToolFinder, FindsAToolInAFolderWithSpacesAndNonAsciiCharacters) {
    const fs::path folder =
        temp_.path() / brace::path_from_utf8("Program Files za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87");
    const fs::path tool = create_program(folder, "ninja.exe");
    env_.set("PATH", path_list({temp_.path() / "empty", folder}, brace::HostOs::windows) + ";");
    const brace::PathToolFinder finder(env_, brace::HostOs::windows);

    EXPECT_EQ(finder.find("ninja"), tool);
}

TEST_F(WindowsPathToolFinder, ReturnsNothingForADriveRelativeName) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "drive-relative paths exist only on Windows";
    }
    create_program(bin(), "cmake.exe");

    EXPECT_EQ(find("C:cmake"), std::nullopt);
}

TEST(PathToolFinder, ReturnsNothingForANameThatClimbsOutOfAFolder) {
    const brace::TempDir temp;
    create_program(temp.path(), host_program_name("mytool"));
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "bin"}, host_os));
    fs::create_directories(temp.path() / "bin");
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("../mytool"), std::nullopt);
}

TEST(PathToolFinder, ReturnsNothingForAnUnterminatedQuotedEntry) {
    const brace::TempDir temp;
    create_program(temp.path() / "bin", "ninja.exe");
    brace::FakeEnvironment env;
    env.set("PATH", "\"" + brace::utf8_from_path(temp.path() / "bin"));
    const brace::PathToolFinder finder(env, brace::HostOs::windows);

    EXPECT_EQ(finder.find("ninja"), std::nullopt);
}

TEST(PathToolFinder, SkipsAFolderNamedLikeTheProgramOnPosix) {
    if (is_windows_host()) {
        GTEST_SKIP() << "execute permission bits exist only on POSIX";
    }
    const brace::TempDir temp;
    fs::create_directories(temp.path() / "first" / "mytool");
    const fs::path tool = create_program(temp.path() / "second", "mytool");
    brace::FakeEnvironment env;
    env.set("PATH", path_list({temp.path() / "first", temp.path() / "second"}, host_os));
    const brace::PathToolFinder finder(env, host_os);

    EXPECT_EQ(finder.find("mytool"), tool);
}

TEST(ToolNameWithOverride, UsesTheVariableWhenItIsSet) {
    brace::FakeEnvironment env;
    env.set("BRACE_CLANG_FORMAT", "/opt/llvm/bin/clang-format");

    EXPECT_EQ(brace::tool_name_with_override(env, "clang-format", "BRACE_CLANG_FORMAT"),
              "/opt/llvm/bin/clang-format");
}

TEST(ToolNameWithOverride, UsesTheDefaultWhenTheVariableIsUnsetOrEmpty) {
    brace::FakeEnvironment env;

    EXPECT_EQ(brace::tool_name_with_override(env, "clang-tidy", "BRACE_CLANG_TIDY"), "clang-tidy");
    env.set("BRACE_CLANG_TIDY", "");
    EXPECT_EQ(brace::tool_name_with_override(env, "clang-tidy", "BRACE_CLANG_TIDY"), "clang-tidy");
}

TEST(ToolNameWithOverride, OverrideIsFoundThroughPathToolFinder) {
    const brace::TempDir temp;
    const fs::path tool =
        create_program(temp.path() / "llvm" / "bin", host_program_name("clang-format"));
    brace::FakeEnvironment env;
    env.set("BRACE_CLANG_FORMAT", brace::utf8_from_path(tool));
    const brace::PathToolFinder finder(env, host_os);

    const std::optional<fs::path> found =
        finder.find(brace::tool_name_with_override(env, "clang-format", "BRACE_CLANG_FORMAT"));

    EXPECT_EQ(found, tool);
}

TEST(IsBareProgramName, AcceptsANameWithoutAFolder) {
    EXPECT_TRUE(brace::is_bare_program_name("cmake"));
    EXPECT_TRUE(brace::is_bare_program_name("clang-format.exe"));
}

TEST(IsBareProgramName, RejectsAbsoluteAndRelativePaths) {
    const fs::path absolute = fs::current_path() / "cmake";

    EXPECT_FALSE(brace::is_bare_program_name(brace::utf8_from_path(absolute)));
    EXPECT_FALSE(brace::is_bare_program_name("tools/cmake"));
    EXPECT_FALSE(brace::is_bare_program_name("../cmake"));
}

TEST(IsBareProgramName, RejectsTextThatIsNotAName) {
    EXPECT_FALSE(brace::is_bare_program_name(""));
    EXPECT_FALSE(brace::is_bare_program_name("\xff"));
    EXPECT_FALSE(brace::is_bare_program_name(std::string_view("cm\0ake", 6)));
}

TEST(IsBareProgramName, RejectsWindowsFolderAndDriveForms) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "backslash and drive letters are path syntax only on Windows";
    }

    EXPECT_FALSE(brace::is_bare_program_name(R"(tools\cmake)"));
    EXPECT_FALSE(brace::is_bare_program_name("C:cmake"));
    EXPECT_FALSE(brace::is_bare_program_name(R"(\cmake)"));
}

TEST(IsBareProgramName, AcceptsNonAsciiNames) {
    EXPECT_TRUE(brace::is_bare_program_name("narzędzie"));
}

TEST(RequireTool, ReturnsThePathOfAFoundTool) {
    brace::FakeToolFinder tools;
    tools.add("cmake", "/usr/bin/cmake");

    EXPECT_EQ(brace::require_tool(tools, "cmake", "install CMake 3.25 or newer"),
              fs::path("/usr/bin/cmake"));
}

TEST(RequireTool, NamesTheMissingToolAndWhatToDo) {
    const brace::FakeToolFinder tools;

    try {
        static_cast<void>(brace::require_tool(tools, "cmake", "install CMake 3.25 or newer"));
        FAIL() << "expected brace::Error";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "cmake not found; install CMake 3.25 or newer");
    }
}

} // namespace
