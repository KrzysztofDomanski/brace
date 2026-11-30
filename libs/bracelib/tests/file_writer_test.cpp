#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/host.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <string>
#include <system_error>

namespace brace {
namespace {

namespace fs = std::filesystem;

// Creating symbolic links needs a privilege or developer mode on Windows; tests that need one
// skip when the OS refuses.
bool try_create_file_symlink(const fs::path& target, const fs::path& link) {
    std::error_code error;
    fs::create_symlink(target, link, error);
    return !error;
}

TEST(DiskFileWriter, WritesTheBytesUnchanged) {
    const TempDir temp;
    DiskFileWriter writer;
    const std::string content = "line one\nline two\r\nno newline at the end";

    writer.write_new_file(temp.path() / "file.txt", content);

    EXPECT_EQ(read_file(temp.path() / "file.txt"), content);
}

TEST(DiskFileWriter, WritesAnEmptyFile) {
    const TempDir temp;
    DiskFileWriter writer;

    writer.write_new_file(temp.path() / "empty.txt", "");

    EXPECT_TRUE(fs::is_regular_file(temp.path() / "empty.txt"));
    EXPECT_EQ(fs::file_size(temp.path() / "empty.txt"), 0U);
}

TEST(DiskFileWriter, RefusesToOverwriteAFile) {
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "file.txt", "original");

    EXPECT_THROW(writer.write_new_file(temp.path() / "file.txt", "new"), Error);

    EXPECT_EQ(read_file(temp.path() / "file.txt"), "original");
}

TEST(DiskFileWriter, RefusesToWriteThroughADanglingLink) {
    const TempDir temp;
    DiskFileWriter writer;
    if (!try_create_file_symlink(temp.path() / "target.txt", temp.path() / "link.txt")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_THROW(writer.write_new_file(temp.path() / "link.txt", "content"), Error);

    EXPECT_FALSE(fs::exists(temp.path() / "target.txt"));
}

TEST(DiskFileWriter, CreatesOneDirectoryLevel) {
    const TempDir temp;
    DiskFileWriter writer;

    writer.create_directory(temp.path() / "sub");

    EXPECT_TRUE(fs::is_directory(temp.path() / "sub"));
}

TEST(DiskFileWriter, RefusesToCreateAnExistingDirectory) {
    const TempDir temp;
    DiskFileWriter writer;
    fs::create_directory(temp.path() / "sub");

    EXPECT_THROW(writer.create_directory(temp.path() / "sub"), Error);
}

TEST(DiskFileWriter, RefusesToCreateADirectoryWithoutItsParent) {
    const TempDir temp;
    DiskFileWriter writer;

    EXPECT_THROW(writer.create_directory(temp.path() / "missing" / "sub"), Error);
}

TEST(DiskFileWriter, ReplacesAFileAndLeavesNoTemporaryFile) {
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "file.txt", "original");

    writer.replace_file(temp.path() / "file.txt", "updated\n");

    EXPECT_EQ(snapshot_tree(temp.path()),
              (std::map<std::string, std::string>{{"file.txt", "updated\n"}}));
}

TEST(DiskFileWriter, RefusesToReplaceALink) {
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "target.txt", "target");
    if (!try_create_file_symlink(temp.path() / "target.txt", temp.path() / "link.txt")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_THROW(writer.replace_file(temp.path() / "link.txt", "replaced"), Error);

    EXPECT_EQ(read_file(temp.path() / "target.txt"), "target");
    EXPECT_TRUE(fs::is_symlink(temp.path() / "link.txt"));
    EXPECT_EQ(fs::read_symlink(temp.path() / "link.txt"), temp.path() / "target.txt");
}

TEST(DiskFileWriter, RefusesToReplaceAFolder) {
    const TempDir temp;
    DiskFileWriter writer;
    fs::create_directory(temp.path() / "sub");

    EXPECT_THROW(writer.replace_file(temp.path() / "sub", "replaced"), Error);

    EXPECT_TRUE(fs::is_directory(temp.path() / "sub"));
}

TEST(DiskFileWriter, KeepsThePermissionsOfTheReplacedFile) {
    if (detect_host().os == HostOs::windows) {
        GTEST_SKIP() << "permission bits exist only on POSIX";
    }
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "file.txt", "original");
    fs::permissions(temp.path() / "file.txt", fs::perms::owner_read | fs::perms::owner_write);

    writer.replace_file(temp.path() / "file.txt", "updated");

    EXPECT_EQ(read_file(temp.path() / "file.txt"), "updated");
    EXPECT_EQ(fs::status(temp.path() / "file.txt").permissions(),
              fs::perms::owner_read | fs::perms::owner_write);
}

TEST(DiskFileWriter, SaysWhenAPathIsTooLongForWindows) {
    if (detect_host().os != HostOs::windows) {
        GTEST_SKIP() << "only Windows has the MAX_PATH limit";
    }
    const TempDir temp;
    DiskFileWriter writer;
    // The test program is not long-path aware, so a path past MAX_PATH fails here whatever the
    // system setting is.
    const fs::path path = temp.path() / (std::string(250, 'a') + ".hpp");

    try {
        writer.write_new_file(path, "content");
        FAIL() << "a path of " << path.native().size() << " characters was written";
    } catch (const Error& error) {
        EXPECT_NE(std::string(error.what())
                      .find("; the path has " + std::to_string(path.native().size()) +
                            " characters, more than the 259 Windows allows unless long paths are "
                            "enabled, so choose a shorter folder or name"),
                  std::string::npos)
            << error.what();
    }
}

TEST(DiskFileWriter, RemovesAFile) {
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "file.txt", "content");

    writer.remove_file(temp.path() / "file.txt");

    EXPECT_FALSE(fs::exists(temp.path() / "file.txt"));
}

TEST(DiskFileWriter, RemovingAMissingFileIsNotAnError) {
    const TempDir temp;
    DiskFileWriter writer;

    EXPECT_NO_THROW(writer.remove_file(temp.path() / "missing.txt"));
    EXPECT_NO_THROW(writer.remove_empty_directory(temp.path() / "missing"));
}

TEST(DiskFileWriter, RemoveFileRefusesAFolder) {
    const TempDir temp;
    DiskFileWriter writer;
    fs::create_directory(temp.path() / "sub");

    EXPECT_THROW(writer.remove_file(temp.path() / "sub"), Error);

    EXPECT_TRUE(fs::is_directory(temp.path() / "sub"));
}

TEST(DiskFileWriter, RemovesAnEmptyDirectory) {
    const TempDir temp;
    DiskFileWriter writer;
    fs::create_directory(temp.path() / "sub");

    writer.remove_empty_directory(temp.path() / "sub");

    EXPECT_FALSE(fs::exists(temp.path() / "sub"));
}

TEST(DiskFileWriter, KeepsADirectoryThatIsNotEmpty) {
    const TempDir temp;
    DiskFileWriter writer;
    write_file(temp.path() / "sub" / "file.txt", "content");

    EXPECT_THROW(writer.remove_empty_directory(temp.path() / "sub"), Error);

    EXPECT_EQ(read_file(temp.path() / "sub" / "file.txt"), "content");
}

} // namespace
} // namespace brace
