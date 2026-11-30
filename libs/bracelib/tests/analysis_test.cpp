#include "bracelib/analysis.hpp"
#include "bracelib/host.hpp"
#include "support/fake_environment.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace brace {
namespace {

using Variables = std::vector<std::pair<std::string, std::string>>;

TEST(SanitizerEnv, StopsAtTheFirstErrorWithAStackTrace) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::windows, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"},
                                    {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, DetectsLeaksOnLinux) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_EQ(variables,
              (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1:detect_leaks=1"},
                         {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, LeavesLeakDetectionOffOnMacos) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::macos, .arm64 = true});

    EXPECT_EQ(variables.front(), (std::pair<std::string, std::string>{
                                     "ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}));
}

TEST(SanitizerEnv, KeepsOptionsTheUserSet) {
    FakeEnvironment env;
    env.set("ASAN_OPTIONS", "detect_leaks=0");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, TreatsAnEmptyValueAsSetByTheUser) {
    FakeEnvironment env;
    env.set("ASAN_OPTIONS", "");
    env.set("UBSAN_OPTIONS", "");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_TRUE(variables.empty());
}

TEST(SanitizerEnv, SetsTheVariableTheUserLeftUnset) {
    FakeEnvironment env;
    env.set("UBSAN_OPTIONS", "print_stacktrace=0");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::windows, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

} // namespace
} // namespace brace
