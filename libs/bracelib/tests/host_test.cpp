#include "bracelib/host.hpp"

#include <gtest/gtest.h>

namespace {

// brace supports Windows, Linux and macOS (spec, non-functional requirements), so every build
// that runs these tests must recognise its own platform.
TEST(DetectHost, RecognisesTheBuildPlatform) {
    EXPECT_NE(brace::detect_host().os, brace::HostOs::other);
}

} // namespace
