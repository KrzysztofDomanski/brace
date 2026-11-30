#include "bracelib/capped_read.hpp"
#include "bracelib/errors.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace brace {
namespace {

namespace fs = std::filesystem;

TEST(ReadCapped, ReadsTheWholeFileByteForByte) {
    const TempDir temp;
    const fs::path file = temp.path() / "CMakeCache.txt";
    write_file(file, "A:STRING=1\r\nB=2\n");

    EXPECT_EQ(read_capped(file, 64), std::optional<std::string>("A:STRING=1\r\nB=2\n"));
}

TEST(ReadCapped, AcceptsAFileOfExactlyTheCap) {
    const TempDir temp;
    const fs::path file = temp.path() / "exact.txt";
    write_file(file, std::string(40000, 'x'));

    const std::optional<std::string> text = read_capped(file, 40000);

    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(text->size(), std::size_t{40000});
}

TEST(ReadCapped, IsEmptyForAFileOverTheCap) {
    const TempDir temp;
    const fs::path file = temp.path() / "big.txt";
    write_file(file, std::string(40001, 'x'));

    EXPECT_EQ(read_capped(file, 40000), std::nullopt);
}

TEST(ReadCapped, MissingFileIsAnErrorNamingIt) {
    const TempDir temp;
    const fs::path file = temp.path() / "missing.txt";

    try {
        (void)read_capped(file, 64);
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()), "could not read " + file.generic_string() +
                                                 "; check that it exists and is readable");
    }
}

} // namespace
} // namespace brace
