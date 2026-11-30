#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/workspace.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace brace {
namespace {

Workspace workspace_with_default(std::string profile) {
    Workspace workspace;
    workspace.root = std::filesystem::path("/work") / "demo";
    workspace.name = "demo";
    workspace.default_profile = std::move(profile);
    return workspace;
}

ProfileFlags profile_named(std::string name) {
    ProfileFlags flags;
    flags.profile = std::move(name);
    return flags;
}

std::string usage_message(const ProfileFlags& flags) {
    try {
        (void)select_preset(flags, workspace_with_default("dev"));
    } catch (const UsageError& error) {
        return error.what();
    }
    return "accepted";
}

TEST(SelectPreset, UsesTheWorkspaceDefaultWithoutFlags) {
    EXPECT_EQ(select_preset(ProfileFlags{}, workspace_with_default("dev")), "dev");
    EXPECT_EQ(select_preset(ProfileFlags{}, workspace_with_default("ci")), "ci");
}

TEST(SelectPreset, ReleaseFlagSelectsRelease) {
    ProfileFlags flags;
    flags.release = true;

    EXPECT_EQ(select_preset(flags, workspace_with_default("dev")), "release");
}

TEST(SelectPreset, DistFlagSelectsDist) {
    ProfileFlags flags;
    flags.dist = true;

    EXPECT_EQ(select_preset(flags, workspace_with_default("dev")), "dist");
}

TEST(SelectPreset, ProfileOptionNamesAnyPreset) {
    EXPECT_EQ(select_preset(profile_named("asan"), workspace_with_default("dev")), "asan");
    EXPECT_EQ(select_preset(profile_named("my-preset_2"), workspace_with_default("dev")),
              "my-preset_2");
}

TEST(SelectPreset, MoreThanOneFlagIsAUsageError) {
    ProfileFlags flags = profile_named("asan");
    flags.release = true;

    EXPECT_EQ(usage_message(flags), "use only one of --release, --dist and --profile");
}

TEST(SelectPreset, RejectsAProfileThatIsNotAPlainName) {
    for (const std::string bad : {"../x", "a/b", "a\\b", "", "dev ", ".", "C:"}) {
        const std::string message = usage_message(profile_named(bad));

        EXPECT_TRUE(message.starts_with("--profile `")) << bad << ": " << message;
        EXPECT_NE(message.find("is not a preset name"), std::string::npos) << message;
    }
}

TEST(SanitizerPreset, MapsEachSanitizerToItsPreset) {
    EXPECT_EQ(sanitizer_preset(Sanitizer::address), "asan");
    EXPECT_EQ(sanitizer_preset(Sanitizer::undefined), "asan");
    EXPECT_EQ(sanitizer_preset(Sanitizer::thread), "tsan");
    EXPECT_EQ(sanitizer_preset(Sanitizer::memory), "msan");
}

TEST(IsSanitizerPreset, IsTrueOnlyForSanitizerPresets) {
    EXPECT_TRUE(is_sanitizer_preset("asan"));
    EXPECT_TRUE(is_sanitizer_preset("tsan"));
    EXPECT_TRUE(is_sanitizer_preset("msan"));
    EXPECT_FALSE(is_sanitizer_preset("dev"));
    EXPECT_FALSE(is_sanitizer_preset("coverage"));
}

TEST(PresetUnavailableReason, EverythingButSanitizersAndCoverageWorksEverywhere) {
    for (const HostOs os : {HostOs::windows, HostOs::linux, HostOs::macos}) {
        for (const char* preset : {"dev", "release", "dist", "asan", "ci", "custom"}) {
            EXPECT_EQ(preset_unavailable_reason(preset, HostInfo{.os = os, .arm64 = false}),
                      std::nullopt)
                << preset;
        }
    }
}

TEST(PresetUnavailableReason, ThreadSanitizerIsNotAvailableOnWindows) {
    const HostInfo windows{.os = HostOs::windows, .arm64 = false};
    const HostInfo macos{.os = HostOs::macos, .arm64 = true};

    EXPECT_EQ(preset_unavailable_reason("tsan", windows),
              "ThreadSanitizer is not available on Windows; use the `asan` preset (`brace test "
              "--sanitize address`) instead");
    EXPECT_EQ(preset_unavailable_reason("tsan", macos), std::nullopt);
}

TEST(PresetUnavailableReason, MemorySanitizerIsLinuxOnly) {
    const HostInfo linux_host{.os = HostOs::linux, .arm64 = false};
    const HostInfo macos{.os = HostOs::macos, .arm64 = false};
    const HostInfo windows{.os = HostOs::windows, .arm64 = false};

    EXPECT_EQ(preset_unavailable_reason("msan", linux_host), std::nullopt);
    EXPECT_EQ(preset_unavailable_reason("msan", macos),
              "MemorySanitizer needs Clang on Linux and is not available on macOS; use the "
              "`asan` preset (`brace test --sanitize address`) instead");
    EXPECT_EQ(preset_unavailable_reason("msan", windows),
              "MemorySanitizer needs Clang on Linux and is not available on Windows; use the "
              "`asan` preset (`brace test --sanitize address`) instead");
}

TEST(PresetUnavailableReason, CoverageIsNotAvailableOnWindows) {
    const HostInfo windows{.os = HostOs::windows, .arm64 = false};
    const HostInfo linux_host{.os = HostOs::linux, .arm64 = false};

    EXPECT_EQ(preset_unavailable_reason("coverage", windows),
              "the coverage preset needs GCC or Clang on Linux or macOS and is not available on "
              "Windows; run `brace coverage` on Linux, macOS or WSL");
    EXPECT_EQ(preset_unavailable_reason("coverage", linux_host), std::nullopt);
}

TEST(RequireAvailablePreset, ThrowsErrorWithTheReason) {
    const HostInfo windows{.os = HostOs::windows, .arm64 = false};

    EXPECT_THROW(require_available_preset("tsan", windows), Error);
    EXPECT_NO_THROW(require_available_preset("asan", windows));
}

TEST(PresetBuildDir, IsBuildSlashPresetUnderTheRoot) {
    const Workspace workspace = workspace_with_default("dev");

    EXPECT_EQ(preset_build_dir(workspace, "asan"),
              std::filesystem::path("/work") / "demo" / "build" / "asan");
}

} // namespace
} // namespace brace
