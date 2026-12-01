#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <type_traits>

namespace {

TEST(ManifestError, PrefixesFileAndLine) {
    const brace::ManifestError error{{.file = "brace.toml", .line = 7}, "`std` must be an integer"};

    EXPECT_STREQ(error.what(), "brace.toml:7: `std` must be an integer");
}

TEST(ManifestError, LeavesOutTheLineWhenItIsUnknown) {
    const brace::ManifestError error{{.file = "brace.toml", .line = 0},
                                     "missing `name` in [workspace]"};

    EXPECT_STREQ(error.what(), "brace.toml: missing `name` in [workspace]");
}

TEST(ManifestError, IsCaughtAsError) {
    EXPECT_THROW(throw brace::ManifestError({.file = "brace.toml", .line = 0}, "bad"),
                 brace::Error);
}

TEST(UsageError, IsCaughtAsError) {
    EXPECT_THROW(throw brace::UsageError("bad name"), brace::Error);
}

TEST(FormatLocation, UsesForwardSlashes) {
    const brace::SourceLocation location{
        .file = std::filesystem::path("libs") / "core" / "brace.toml", .line = 2};

    EXPECT_EQ(brace::format_location(location), "libs/core/brace.toml:2");
}

TEST(ManifestError, WritesANonAsciiFileNameAsUtf8) {
    const brace::ManifestError error{
        {.file = brace::path_from_utf8("libs/caf\xc3\xa9/brace.toml"), .line = 4}, "bad kind"};

    EXPECT_STREQ(error.what(), "libs/caf\xc3\xa9/brace.toml:4: bad kind");
}

TEST(UsageError, IsNotAManifestError) {
    static_assert(!std::is_base_of_v<brace::ManifestError, brace::UsageError>);
    static_assert(!std::is_base_of_v<brace::UsageError, brace::ManifestError>);
}

} // namespace
