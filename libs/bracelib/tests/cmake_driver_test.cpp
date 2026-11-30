#include "bracelib/cmake_driver.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/workspace.hpp"
#include "support/command_harness.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Args = std::vector<std::string>;

Member member(std::string name, MemberKind kind) {
    Member result;
    result.name = std::move(name);
    result.kind = kind;
    result.path = fs::path(is_library(kind) ? "libs" : "apps") / result.name;
    return result;
}

Workspace workspace_of(std::vector<Member> members, fs::path root = fs::path("/work/demo")) {
    Workspace workspace;
    workspace.root = std::move(root);
    workspace.name = "demo";
    workspace.default_profile = "dev";
    workspace.members = std::move(members);
    return workspace;
}

constexpr std::string_view windows_help = R"(Usage

  cmake [options] <path-to-source>

Generators

The following generators are available on this platform (* marks default):
* Visual Studio 18 2026        = Generates Visual Studio 2026 project files.
                                 Use -A option to specify architecture.
  Visual Studio 17 2022        = Generates Visual Studio 2022 project files.
  Ninja                        = Generates build.ninja files.
)";

TEST(DefaultGeneratorFromHelp, ReadsTheStarredGenerator) {
    EXPECT_EQ(default_generator_from_help(windows_help),
              std::optional<std::string>("Visual Studio 18 2026"));
}

TEST(DefaultGeneratorFromHelp, ReadsANameWhoseDescriptionWrapsToTheNextLine) {
    const std::string help = "Generators\r\n* CodeBlocks - Unix Makefiles And Something Long\r\n"
                             "                               = Generates files.\r\n";

    EXPECT_EQ(default_generator_from_help(help),
              std::optional<std::string>("CodeBlocks - Unix Makefiles And Something Long"));
}

TEST(DefaultGeneratorFromHelp, IsEmptyWithoutAStarredLine) {
    EXPECT_EQ(default_generator_from_help("Generators\n  Ninja = Generates build.ninja files.\n"),
              std::nullopt);
    EXPECT_EQ(default_generator_from_help(""), std::nullopt);
}

TEST(FallbackGenerator, IsVisualStudioOnWindowsAndMakefilesElsewhere) {
    EXPECT_EQ(fallback_generator(HostInfo{.os = HostOs::windows, .arm64 = false}),
              "Visual Studio 17 2022");
    EXPECT_EQ(fallback_generator(HostInfo{.os = HostOs::linux, .arm64 = false}), "Unix Makefiles");
    EXPECT_EQ(fallback_generator(HostInfo{.os = HostOs::macos, .arm64 = true}), "Unix Makefiles");
}

TEST(ConfigureCommandLine, RunsThePresetFromTheRoot) {
    const Workspace workspace = workspace_of({});

    const Command command = configure_command(workspace, "dev", GeneratorOverride{});

    EXPECT_EQ(command.program, "cmake");
    EXPECT_EQ(command.args, (Args{"--preset", "dev"}));
    EXPECT_EQ(command.working_dir, workspace.root);
    EXPECT_TRUE(command.env.empty());
}

TEST(ConfigureCommandLine, PassesTheGeneratorOverride) {
    const Command command = configure_command(workspace_of({}), "release",
                                              GeneratorOverride{.generator = "Unix Makefiles"});

    EXPECT_EQ(command.args, (Args{"--preset", "release", "-G", "Unix Makefiles"}));
}

TEST(BuildCommandLine, BuildsEverythingByDefault) {
    const Command command = build_command(workspace_of({}), "dev", BuildOptions{});

    EXPECT_EQ(command.program, "cmake");
    EXPECT_EQ(command.args, (Args{"--build", "--preset", "dev"}));
    EXPECT_EQ(command.working_dir, fs::path("/work/demo"));
}

TEST(BuildCommandLine, PassesConfigurationTargetsJobsAndVerbose) {
    const BuildOptions options{
        .targets = {"core", "core_tests"}, .jobs = 8, .verbose = true, .configuration = "Debug"};

    const Command command = build_command(workspace_of({}), "dev", options);

    EXPECT_EQ(command.args, (Args{"--build", "--preset", "dev", "--config", "Debug", "--target",
                                  "core", "core_tests", "-j", "8", "-v"}));
}

TEST(CtestCommandLine, RunsThePresetFromTheRoot) {
    const Command command = ctest_command(workspace_of({}), "dev", TestSelection{});

    EXPECT_EQ(command.program, "ctest");
    EXPECT_EQ(command.args, (Args{"--preset", "dev"}));
    EXPECT_EQ(command.working_dir, fs::path("/work/demo"));
}

TEST(CtestCommandLine, SelectsByAnchoredMemberLabelAndFilterThenAppendsExtraArgs) {
    const TestSelection selection{.member = "core",
                                  .filter = "Add.*",
                                  .extra = {"--repeat", "until-fail:3"},
                                  .configuration = "Debug",
                                  .env = {{"ASAN_OPTIONS", "x=1"}}};

    const Command command = ctest_command(workspace_of({}), "asan", selection);

    EXPECT_EQ(command.args, (Args{"--preset", "asan", "-C", "Debug", "-L", "^core$", "-R", "Add.*",
                                  "--repeat", "until-fail:3"}));
    EXPECT_EQ(command.env,
              (std::vector<std::pair<std::string, std::string>>{{"ASAN_OPTIONS", "x=1"}}));
}

TEST(MemberBuildTargets, AreEveryTargetTheMemberCreates) {
    EXPECT_EQ(member_build_targets(member("server", MemberKind::app)),
              (Args{"server", "server_core", "server_tests"}));
    EXPECT_EQ(member_build_targets(member("core", MemberKind::static_library)),
              (Args{"core", "core_tests", "core_example_basic"}));
}

TEST(ReadCacheValue, ReadsTypedAndUntypedEntries) {
    const TempDir temp;
    const fs::path cache = temp.path() / "CMakeCache.txt";
    write_file(cache, "// comment: CMAKE_BUILD_TYPE:STRING=Wrong\r\n"
                      "# CMAKE_BUILD_TYPE=Wrong\r\n"
                      "CMAKE_BUILD_TYPE_EXTRA:STRING=Wrong\r\n"
                      "CMAKE_BUILD_TYPE:STRING=RelWithDebInfo\r\n"
                      "PLAIN=a=b\n");

    EXPECT_EQ(read_cache_value(cache, "CMAKE_BUILD_TYPE"),
              std::optional<std::string>("RelWithDebInfo"));
    EXPECT_EQ(read_cache_value(cache, "PLAIN"), std::optional<std::string>("a=b"));
    EXPECT_EQ(read_cache_value(cache, "MISSING"), std::nullopt);
}

TEST(ReadCacheValue, IsEmptyWhenTheCacheIsMissing) {
    const TempDir temp;

    EXPECT_EQ(read_cache_value(temp.path() / "CMakeCache.txt", "CMAKE_BUILD_TYPE"), std::nullopt);
}

TEST(MultiConfigConfiguration, IsTheBuildTypeForMultiConfigGenerators) {
    const TempDir temp;
    write_file(temp.path() / "CMakeCache.txt",
               "CMAKE_BUILD_TYPE:STRING=Debug\n"
               "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release;MinSizeRel;RelWithDebInfo\n");

    EXPECT_EQ(multi_config_configuration(temp.path()), std::optional<std::string>("Debug"));
}

TEST(MultiConfigConfiguration, IsEmptyForSingleConfigGeneratorsAndUnconfiguredFolders) {
    const TempDir temp;
    const fs::path ninja = temp.path() / "ninja";
    write_file(ninja / "CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Debug\n");

    EXPECT_EQ(multi_config_configuration(ninja), std::nullopt);
    EXPECT_EQ(multi_config_configuration(temp.path() / "missing"), std::nullopt);
}

TEST(FindBuiltExecutable, FindsThePlainOrExeFileInBin) {
    const TempDir temp;
    write_file(temp.path() / "bin" / "server.exe", "");
    write_file(temp.path() / "bin" / "tool", "");

    EXPECT_EQ(find_built_executable(temp.path(), "server", ""),
              std::optional<fs::path>(temp.path() / "bin" / "server.exe"));
    EXPECT_EQ(find_built_executable(temp.path(), "tool", ""),
              std::optional<fs::path>(temp.path() / "bin" / "tool"));
}

TEST(FindBuiltExecutable, LooksInTheConfigurationFolderOfMultiConfigBuilds) {
    const TempDir temp;
    write_file(temp.path() / "bin" / "Debug" / "server.exe", "");

    EXPECT_EQ(find_built_executable(temp.path(), "server", "Debug"),
              std::optional<fs::path>(temp.path() / "bin" / "Debug" / "server.exe"));
}

TEST(FindBuiltExecutable, IgnoresFoldersAndMissingFiles) {
    const TempDir temp;
    fs::create_directories(temp.path() / "bin" / "server");

    EXPECT_EQ(find_built_executable(temp.path(), "server", ""), std::nullopt);
    EXPECT_EQ(find_built_executable(temp.path(), "other", "Debug"), std::nullopt);
}

// ensure_configured against a real folder, with recorded processes and fake tools.
struct ConfigureFixture {
    ConfigureFixture() {
        harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
        harness.tools.add("ninja", harness.temp.path() / "fake-bin" / "ninja");
    }

    // build/<preset> as `generator` leaves it after a successful configure.
    void configured(const std::string& preset, const std::string& generator,
                    const std::string& build_file) const {
        const fs::path build = workspace.root / "build" / preset;
        write_file(build / "CMakeCache.txt", "CMAKE_GENERATOR:INTERNAL=" + generator + "\n");
        write_file(build / build_file, "");
    }

    [[nodiscard]] int configure(std::string_view preset, HostOs os = HostOs::linux) {
        Context ctx = harness.context();
        ctx.set_host(HostInfo{.os = os, .arm64 = false});
        return ensure_configured(ctx, workspace, preset);
    }

    CommandHarness harness;
    Workspace workspace = workspace_of({}, harness.temp.path());
};

TEST(EnsureConfigured, ConfiguresWhenTheCacheIsMissing) {
    ConfigureFixture fixture;

    const int code = fixture.configure("dev");

    EXPECT_EQ(code, 0);
    ASSERT_EQ(fixture.harness.runner.commands().size(), 1U);
    const Command& command = fixture.harness.runner.commands().front();
    EXPECT_EQ(command.program, "cmake");
    EXPECT_EQ(command.args, (Args{"--preset", "dev"}));
    EXPECT_EQ(command.working_dir, fixture.workspace.root);
    EXPECT_EQ(fixture.harness.console.err(), "> cmake --preset dev\n");
}

TEST(EnsureConfigured, SkipsAConfiguredPreset) {
    ConfigureFixture fixture;
    fixture.configured("dev", "Ninja", "build.ninja");

    const int code = fixture.configure("dev");

    EXPECT_EQ(code, 0);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(EnsureConfigured, SkipsAFolderConfiguredByAnotherGenerator) {
    ConfigureFixture fixture;
    fixture.configured("dev", "Visual Studio 18 2026", "demo.sln");
    fixture.configured("release", "Unix Makefiles", "Makefile");
    fixture.configured("asan", "Visual Studio 18 2026", "demo.slnx");

    (void)fixture.configure("dev");
    (void)fixture.configure("release");
    (void)fixture.configure("asan");

    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(EnsureConfigured, ConfiguresAgainAfterAFailedConfigure) {
    ConfigureFixture fixture;
    const fs::path build = fixture.workspace.root / "build";
    write_file(build / "dev" / "CMakeCache.txt", "CMAKE_GENERATOR:INTERNAL=Ninja\n");
    write_file(build / "release" / "CMakeCache.txt",
               "CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022\n");
    write_file(build / "release" / "build.ninja", "");
    write_file(build / "asan" / "CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Debug\n");

    (void)fixture.configure("dev");
    (void)fixture.configure("release");
    (void)fixture.configure("asan");

    ASSERT_EQ(fixture.harness.runner.commands().size(), 3U);
    EXPECT_EQ(fixture.harness.runner.commands().at(0).args, (Args{"--preset", "dev"}));
    EXPECT_EQ(fixture.harness.runner.commands().at(1).args, (Args{"--preset", "release"}));
    EXPECT_EQ(fixture.harness.runner.commands().at(2).args, (Args{"--preset", "asan"}));
}

TEST(EnsureConfigured, ConfiguresAPresetWhoseNeighbourIsConfigured) {
    ConfigureFixture fixture;
    write_file(fixture.workspace.root / "build" / "dev" / "CMakeCache.txt", "");

    (void)fixture.configure("asan");

    ASSERT_EQ(fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(fixture.harness.runner.commands().front().args, (Args{"--preset", "asan"}));
}

TEST(EnsureConfigured, ReturnsTheExitCodeOfAFailedConfigure) {
    ConfigureFixture fixture;
    fixture.harness.runner.script_exit_code("cmake", 3);

    EXPECT_EQ(fixture.configure("dev"), 3);
}

TEST(EnsureConfigured, WithoutNinjaUsesCMakesDefaultGeneratorAndRecommendsNinja) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    harness.runner.script_output("cmake", std::string(windows_help));
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::windows, .arm64 = false});

    (void)ensure_configured(ctx, workspace, "dev");

    ASSERT_EQ(harness.runner.commands().size(), 2U);
    EXPECT_EQ(harness.runner.commands().at(0).args, (Args{"--help"}));
    EXPECT_EQ(harness.runner.commands().at(1).args,
              (Args{"--preset", "dev", "-G", "Visual Studio 18 2026"}));
    EXPECT_NE(harness.console.err().find(
                  "warning: ninja not found, so build/dev is configured with the `Visual Studio 18 "
                  "2026` generator; installing Ninja is recommended (then run `brace clean "
                  "--profile dev` to switch to it)"),
              std::string::npos)
        << harness.console.err();
}

TEST(EnsureConfigured, InADryRunCallsTheGeneratorAGuess) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::windows, .arm64 = false});
    ctx.set_dry_run(true);

    (void)ensure_configured(ctx, workspace, "dev");

    EXPECT_NE(harness.console.err().find(
                  "warning: ninja not found, so build/dev would be configured with the `Visual "
                  "Studio 17 2022` generator (a guess: a dry run does not ask cmake for its "
                  "default); installing Ninja is recommended (then run `brace clean --profile "
                  "dev` to switch to it)"),
              std::string::npos)
        << harness.console.err();
}

TEST(EnsureConfigured, WithoutNinjaFallsBackWhenCMakeNamesNoDefault) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::linux, .arm64 = false});

    (void)ensure_configured(ctx, workspace, "dev");

    ASSERT_EQ(harness.runner.commands().size(), 2U);
    EXPECT_EQ(harness.runner.commands().at(1).args,
              (Args{"--preset", "dev", "-G", "Unix Makefiles"}));
}

TEST(EnsureConfigured, MissingCMakeIsAnErrorWithAnInstallHint) {
    CommandHarness harness;
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();

    try {
        (void)ensure_configured(ctx, workspace, "dev");
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(),
                     "cmake not found; install CMake 3.25 or newer and add it to PATH");
    }
    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(CtestCommandLine, KeepsFilterAndExtraArgumentsAsSingleArguments) {
    const TestSelection selection{.member = {},
                                  .filter = "Greet (fast|slow)$",
                                  .extra = {"--output-junit", "out dir/r.xml", ""},
                                  .configuration = {},
                                  .env = {}};

    const Command command = ctest_command(workspace_of({}), "dev", selection);

    EXPECT_EQ(command.args, (Args{"--preset", "dev", "-R", "Greet (fast|slow)$", "--output-junit",
                                  "out dir/r.xml", ""}));
}

TEST(FindBuiltExecutable, PrefersTheSingleConfigFolderOverTheConfigurationFolder) {
    const TempDir temp;
    write_file(temp.path() / "bin" / "server.exe", "");
    write_file(temp.path() / "bin" / "Debug" / "server.exe", "");

    EXPECT_EQ(find_built_executable(temp.path(), "server", "Debug"),
              std::optional<fs::path>(temp.path() / "bin" / "server.exe"));
}

TEST(EnsureConfigured, ConfiguresWhenTheCachePathIsAFolder) {
    ConfigureFixture fixture;
    fs::create_directories(fixture.workspace.root / "build" / "dev" / "CMakeCache.txt");

    (void)fixture.configure("dev");

    ASSERT_EQ(fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(fixture.harness.runner.commands().front().args, (Args{"--preset", "dev"}));
}

TEST(EnsureConfigured, WithoutNinjaIgnoresTheOutputOfAFailedCMakeHelp) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    harness.runner.script_output("cmake", std::string(windows_help));
    harness.runner.script_exit_code("cmake", 1);
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::windows, .arm64 = false});

    (void)ensure_configured(ctx, workspace, "dev");

    ASSERT_EQ(harness.runner.commands().size(), 2U);
    EXPECT_EQ(harness.runner.commands().at(1).args,
              (Args{"--preset", "dev", "-G", "Visual Studio 17 2022"}));
}

TEST(EnsureConfigured, WithNinjaDoesNotAskCMakeForItsDefaultGenerator) {
    ConfigureFixture fixture;

    (void)fixture.configure("dev", HostOs::windows);

    ASSERT_EQ(fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(fixture.harness.runner.commands().front().args, (Args{"--preset", "dev"}));
    EXPECT_EQ(fixture.harness.console.err().find("ninja not found"), std::string::npos);
}

TEST(DefaultGeneratorFromHelp, IgnoresStarredLinesOutsideTheGeneratorsSection) {
    const std::string help = "Usage\n* Not A Generator = note\n\nGenerators\n"
                             "  Ninja = Generates build.ninja files.\n";

    EXPECT_EQ(default_generator_from_help(help), std::nullopt);
}

TEST(EnsureConfigured, WithoutNinjaIgnoresANinjaDefaultFromTheEnvironment) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    harness.runner.script_output("cmake", "Generators\n* Ninja = Generates build.ninja files.\n"
                                          "  Unix Makefiles = Generates standard makefiles.\n");
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::linux, .arm64 = false});

    (void)ensure_configured(ctx, workspace, "dev");

    ASSERT_EQ(harness.runner.commands().size(), 2U);
    EXPECT_EQ(harness.runner.commands().at(1).args,
              (Args{"--preset", "dev", "-G", "Unix Makefiles"}));
}

TEST(ReadCacheValue, RefusesACacheOver16MiB) {
    const TempDir temp;
    const fs::path cache = temp.path() / "build" / "dev" / "CMakeCache.txt";
    write_file(cache, "CMAKE_BUILD_TYPE:STRING=Debug\n" + std::string(16 * 1024 * 1024, '#'));

    try {
        (void)read_cache_value(cache, "CMAKE_BUILD_TYPE");
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "build/dev/CMakeCache.txt is larger than 16 MiB; delete the folder with `brace "
                  "clean --profile dev` and build again");
    }
}

TEST(ReadCacheValue, ShowsTheWholePathOfACacheOutsideAPresetFolder) {
    const TempDir temp;
    const fs::path cache = temp.path() / "elsewhere" / "CMakeCache.txt";
    fs::create_directories(cache);

    try {
        (void)read_cache_value(cache, "CMAKE_BUILD_TYPE");
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  cache.generic_string() +
                      " is a link or not a regular file; delete the folder that holds it and "
                      "build again");
    }
}

TEST(ReadCacheValue, RefusesACacheThatIsNotARegularFile) {
    const TempDir temp;
    fs::create_directories(temp.path() / "CMakeCache.txt");

    EXPECT_THROW((void)read_cache_value(temp.path() / "CMakeCache.txt", "CMAKE_BUILD_TYPE"), Error);
}

TEST(ReadCacheValue, RefusesACacheThatIsASymbolicLink) {
    const TempDir temp;
    write_file(temp.path() / "elsewhere.txt", "CMAKE_BUILD_TYPE:STRING=Debug\n");
    std::error_code error;
    fs::create_symlink(temp.path() / "elsewhere.txt", temp.path() / "CMakeCache.txt", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_THROW((void)read_cache_value(temp.path() / "CMakeCache.txt", "CMAKE_BUILD_TYPE"), Error);
}

TEST(MultiConfigConfiguration, RefusesABuildTypeThatIsNotAPlainName) {
    for (const char* bad : {"../../evil", "C:/Windows/System32", "/usr/bin", "Debug Release"}) {
        const TempDir temp;
        write_file(temp.path() / "CMakeCache.txt",
                   std::string("CMAKE_BUILD_TYPE:STRING=") + bad +
                       "\nCMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n");

        EXPECT_THROW((void)multi_config_configuration(temp.path()), Error) << bad;
    }
}

TEST(MultiConfigConfiguration, NamesTheCacheAndTheValueWhenRefusing) {
    const TempDir temp;
    const fs::path build_dir = temp.path() / "build" / "asan";
    write_file(build_dir / "CMakeCache.txt",
               "CMAKE_BUILD_TYPE:STRING=../x\nCMAKE_CONFIGURATION_TYPES:STRING=Debug\n");

    try {
        (void)multi_config_configuration(build_dir);
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "build/asan/CMakeCache.txt sets CMAKE_BUILD_TYPE to `../x`, which is not a "
                  "configuration name such as `Debug`; delete the folder with `brace clean "
                  "--profile asan` and build again");
    }
}

// built_executable over a real build folder.
struct BuiltExecutableFixture {
    [[nodiscard]] fs::path executable(std::string_view preset, std::string_view target,
                                      HostOs os = HostOs::linux, bool dry_run = false) {
        Context ctx = harness.context();
        ctx.set_host(HostInfo{.os = os, .arm64 = false});
        ctx.set_dry_run(dry_run);
        return built_executable(ctx, workspace, preset, target);
    }

    CommandHarness harness;
    Workspace workspace = workspace_of({}, harness.temp.path());
    fs::path bin = harness.temp.path() / "build" / "dev" / "bin";
};

TEST(BuiltExecutable, FindsTheExecutableInBin) {
    BuiltExecutableFixture fixture;
    write_file(fixture.bin / "server.exe", "binary");

    EXPECT_EQ(fixture.executable("dev", "server"), fixture.bin / "server.exe");
}

TEST(BuiltExecutable, LooksInTheConfigurationFolderOfAMultiConfigBuild) {
    BuiltExecutableFixture fixture;
    write_file(fixture.harness.temp.path() / "build" / "dev" / "CMakeCache.txt",
               "CMAKE_BUILD_TYPE:STRING=Release\nCMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n");
    write_file(fixture.bin / "Release" / "server.exe", "binary");

    EXPECT_EQ(fixture.executable("dev", "server"), fixture.bin / "Release" / "server.exe");
}

TEST(BuiltExecutable, DryRunGivesTheSingleConfigPathForTheHost) {
    BuiltExecutableFixture fixture;

    EXPECT_EQ(fixture.executable("dev", "server", HostOs::windows, true),
              fixture.bin / "server.exe");
    EXPECT_EQ(fixture.executable("dev", "server", HostOs::linux, true), fixture.bin / "server");
}

TEST(BuiltExecutable, MissingExecutableIsAnErrorNamingTheBinFolder) {
    BuiltExecutableFixture fixture;

    try {
        (void)fixture.executable("dev", "server");
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "built `server` but found no executable for it in "
                                   "build/dev/bin; check that the target is an executable");
    }
}

TEST(EnsureConfigured, SkipsEachGeneratorWhoseBuildFileIsThere) {
    ConfigureFixture fixture;
    fixture.configured("dev", "Ninja Multi-Config", "build.ninja");
    fixture.configured("release", "MinGW Makefiles", "Makefile");
    fixture.configured("dist", "NMake Makefiles", "Makefile");
    write_file(fixture.workspace.root / "build" / "ci" / "CMakeCache.txt",
               "CMAKE_GENERATOR:INTERNAL=Xcode\n");
    fs::create_directories(fixture.workspace.root / "build" / "ci" / "demo.xcodeproj");

    for (const std::string_view preset : {"dev", "release", "dist", "ci"}) {
        EXPECT_EQ(fixture.configure(preset), 0) << preset;
    }

    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(EnsureConfigured, ConfiguresAgainWhenTheGeneratorsBuildFileIsMissing) {
    ConfigureFixture fixture;
    const fs::path build = fixture.workspace.root / "build";
    write_file(build / "dev" / "CMakeCache.txt", "CMAKE_GENERATOR:INTERNAL=Xcode\n");
    write_file(build / "release" / "CMakeCache.txt", "CMAKE_GENERATOR:INTERNAL=MinGW Makefiles\n");
    write_file(build / "release" / "build.ninja", "");
    write_file(build / "dist" / "CMakeCache.txt",
               "CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022\n");
    write_file(build / "dist" / "demo.vcxproj", "");
    write_file(build / "ci" / "CMakeCache.txt", "CMAKE_GENERATOR:INTERNAL=Ninja\n");
    fs::create_directories(build / "ci" / "build.ninja");

    for (const std::string_view preset : {"dev", "release", "dist", "ci"}) {
        (void)fixture.configure(preset);
    }

    ASSERT_EQ(fixture.harness.runner.commands().size(), 4U);
    EXPECT_EQ(fixture.harness.runner.commands().at(0).args, (Args{"--preset", "dev"}));
    EXPECT_EQ(fixture.harness.runner.commands().at(1).args, (Args{"--preset", "release"}));
    EXPECT_EQ(fixture.harness.runner.commands().at(2).args, (Args{"--preset", "dist"}));
    EXPECT_EQ(fixture.harness.runner.commands().at(3).args, (Args{"--preset", "ci"}));
}

TEST(EnsureConfigured, TrustsTheCacheOfAGeneratorItDoesNotKnow) {
    ConfigureFixture fixture;
    write_file(fixture.workspace.root / "build" / "dev" / "CMakeCache.txt",
               "CMAKE_GENERATOR:INTERNAL=Watcom WMake\n");

    (void)fixture.configure("dev");

    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(EnsureConfigured, WithoutNinjaIgnoresAStarredNinjaMultiConfig) {
    CommandHarness harness;
    harness.tools.add("cmake", harness.temp.path() / "fake-bin" / "cmake");
    harness.runner.script_output("cmake",
                                 "Generators\r\n* Ninja Multi-Config = Generates build-<Config>"
                                 ".ninja files.\r\n  Visual Studio 17 2022 = Generates files.\r\n");
    const Workspace workspace = workspace_of({}, harness.temp.path());
    Context ctx = harness.context();
    ctx.set_host(HostInfo{.os = HostOs::windows, .arm64 = false});

    (void)ensure_configured(ctx, workspace, "dev");

    ASSERT_EQ(harness.runner.commands().size(), 2U);
    EXPECT_EQ(harness.runner.commands().at(1).args,
              (Args{"--preset", "dev", "-G", "Visual Studio 17 2022"}));
}

} // namespace
} // namespace brace
