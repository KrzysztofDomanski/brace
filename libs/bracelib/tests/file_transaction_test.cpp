#include "bracelib/errors.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/file_writer.hpp"
#include "support/failing_file_writer.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <climits>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Tree = std::map<std::string, std::string>;

// Forwards the first `working_calls` calls, then fails every call after them, rollback calls
// included, so the transaction has to report what it could not undo.
class BreakingFileWriter final : public FileWriter {
public:
    BreakingFileWriter(FileWriter& inner, int working_calls)
        : inner_(&inner), working_calls_(working_calls) {}

    void create_directory(const fs::path& path) override {
        check();
        inner_->create_directory(path);
    }
    void write_new_file(const fs::path& path, std::string_view content) override {
        check();
        inner_->write_new_file(path, content);
    }
    void replace_file(const fs::path& path, std::string_view content) override {
        check();
        inner_->replace_file(path, content);
    }
    void remove_file(const fs::path& path) override {
        check();
        inner_->remove_file(path);
    }
    void remove_empty_directory(const fs::path& path) override {
        check();
        inner_->remove_empty_directory(path);
    }

private:
    void check() {
        if (++calls_ > working_calls_) {
            throw Error("the disk is gone");
        }
    }

    FileWriter* inner_;
    int working_calls_;
    int calls_ = 0;
};

constexpr std::string_view manifest_before = "members = [\"apps/demo\"]\n";
constexpr std::string_view manifest_after = "members = [\"apps/demo\", \"libs/core\"]\n";
constexpr std::string_view cmake_before = "add_subdirectory(apps/demo)\n";
constexpr std::string_view cmake_after =
    "add_subdirectory(libs/core)\nadd_subdirectory(apps/demo)\n";

// A workspace-like folder with the two files `add` replaces, and one folder of the user's.
void write_existing_files(const fs::path& root) {
    write_file(root / "brace.toml", std::string(manifest_before));
    write_file(root / "CMakeLists.txt", std::string(cmake_before));
    write_file(root / "apps" / "demo" / "main.cpp", "int main() {}\n");
}

// New files in a new member folder (two levels to create) and in an existing folder, plus both
// replacements.
FileTransaction add_member_transaction(FileWriter& writer, const fs::path& root) {
    FileTransaction transaction(writer, root);
    transaction.add_new_file("libs/core/src/core.cpp", "int core() { return 1; }\n");
    transaction.add_new_file("libs/core/brace.toml", "[package]\n");
    transaction.add_new_file("apps/demo/extra.txt", "extra\n");
    transaction.add_replacement("brace.toml", std::string(manifest_before),
                                std::string(manifest_after));
    transaction.add_replacement("CMakeLists.txt", std::string(cmake_before),
                                std::string(cmake_after));
    return transaction;
}

int calls_of_a_full_commit() {
    const TempDir temp;
    write_existing_files(temp.path());
    DiskFileWriter disk;
    FailingFileWriter counting{disk, INT_MAX};
    FileTransaction transaction = add_member_transaction(counting, temp.path());
    transaction.commit();
    return counting.calls();
}

TEST(FileTransaction, WritesNewFilesAndReplacements) {
    const TempDir temp;
    write_existing_files(temp.path());
    DiskFileWriter disk;
    FileTransaction transaction = add_member_transaction(disk, temp.path());

    transaction.commit();

    EXPECT_EQ(snapshot_tree(temp.path()),
              (Tree{
                  {"CMakeLists.txt", std::string(cmake_after)},
                  {"apps", "<dir>"},
                  {"apps/demo", "<dir>"},
                  {"apps/demo/extra.txt", "extra\n"},
                  {"apps/demo/main.cpp", "int main() {}\n"},
                  {"brace.toml", std::string(manifest_after)},
                  {"libs", "<dir>"},
                  {"libs/core", "<dir>"},
                  {"libs/core/brace.toml", "[package]\n"},
                  {"libs/core/src", "<dir>"},
                  {"libs/core/src/core.cpp", "int core() { return 1; }\n"},
              }));
}

TEST(FileTransaction, CreatesTheRootWhenItIsMissing) {
    const TempDir temp;
    DiskFileWriter disk;
    FileTransaction transaction(disk, temp.path() / "new" / "demo");
    transaction.add_new_file("README.md", "# demo\n");

    transaction.commit();

    EXPECT_EQ(read_file(temp.path() / "new" / "demo" / "README.md"), "# demo\n");
}

TEST(FileTransaction, ListsPlannedPathsInTheOrderTheyWereAdded) {
    const TempDir temp;
    DiskFileWriter disk;
    const FileTransaction transaction = add_member_transaction(disk, temp.path());

    const std::vector<fs::path> created = transaction.new_file_paths();
    const std::vector<fs::path> replaced = transaction.replaced_paths();

    EXPECT_EQ(created, (std::vector<fs::path>{"libs/core/src/core.cpp", "libs/core/brace.toml",
                                              "apps/demo/extra.txt"}));
    EXPECT_EQ(replaced, (std::vector<fs::path>{"brace.toml", "CMakeLists.txt"}));
}

TEST(FileTransaction, RefusesAnExistingNewFileBeforeWritingAnything) {
    const TempDir temp;
    write_existing_files(temp.path());
    write_file(temp.path() / "apps" / "demo" / "extra.txt", "the user's file");
    const Tree before = snapshot_tree(temp.path());
    DiskFileWriter disk;
    FileTransaction transaction = add_member_transaction(disk, temp.path());

    try {
        transaction.commit();
        FAIL() << "an existing file was accepted";
    } catch (const Error& error) {
        EXPECT_NE(std::string(error.what()).find("apps/demo/extra.txt already exists"),
                  std::string::npos)
            << error.what();
    }

    EXPECT_EQ(snapshot_tree(temp.path()), before);
}

TEST(FileTransaction, LeavesEverythingAsItWasWhenAnyWriteFails) {
    const int total_calls = calls_of_a_full_commit();
    ASSERT_EQ(total_calls, 8); // 3 folders, 3 files and 2 replacements

    for (int failing_call = 1; failing_call <= total_calls; ++failing_call) {
        const TempDir temp;
        write_existing_files(temp.path());
        const Tree before = snapshot_tree(temp.path());
        DiskFileWriter disk;
        FailingFileWriter failing{disk, failing_call};
        FileTransaction transaction = add_member_transaction(failing, temp.path());

        EXPECT_THROW(transaction.commit(), Error) << "failing call " << failing_call;

        EXPECT_EQ(snapshot_tree(temp.path()), before) << "failing call " << failing_call;
    }
}

TEST(FileTransaction, RemovesTheRootItCreatedWhenAWriteFails) {
    const TempDir temp;
    DiskFileWriter disk;
    FailingFileWriter failing{disk, 4}; // new, new/demo, new/demo/src, then the first file
    FileTransaction transaction(failing, temp.path() / "new" / "demo");
    transaction.add_new_file("src/main.cpp", "int main() {}\n");

    EXPECT_THROW(transaction.commit(), Error);

    EXPECT_EQ(snapshot_tree(temp.path()), Tree{});
}

TEST(FileTransaction, RethrowsTheOriginalError) {
    const TempDir temp;
    DiskFileWriter disk;
    FailingFileWriter failing{disk, 2};
    FileTransaction transaction(failing, temp.path());
    transaction.add_new_file("a.txt", "a");
    transaction.add_new_file("b.txt", "b");

    try {
        transaction.commit();
        FAIL() << "the injected failure was not rethrown";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()), "injected failure in write_new_file for " +
                                                 (temp.path() / "b.txt").generic_string());
    }
}

TEST(FileTransaction, NamesWhatItCouldNotUndo) {
    const TempDir temp;
    DiskFileWriter disk;
    BreakingFileWriter breaking{disk, 1}; // the first file is written, everything after fails
    FileTransaction transaction(breaking, temp.path());
    transaction.add_new_file("a.txt", "a");
    transaction.add_new_file("b.txt", "b");

    try {
        transaction.commit();
        FAIL() << "the failure was not reported";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()), "the disk is gone; could not undo the changes to " +
                                                 (temp.path() / "a.txt").generic_string() +
                                                 ", so check them by hand");
    }
}

TEST(FileTransaction, RefusesToWriteThroughALinkedFolder) {
    const TempDir temp;
    const TempDir outside;
    std::error_code error;
    fs::create_directory_symlink(outside.path(), temp.path() / "linked", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    DiskFileWriter disk;
    FileTransaction transaction(disk, temp.path());
    transaction.add_new_file(fs::path("linked") / "sub" / "file.txt", "content");

    try {
        transaction.commit();
        FAIL() << "a file was written through a link";
    } catch (const Error& failure) {
        EXPECT_EQ(std::string(failure.what()),
                  "`" + (temp.path() / "linked").generic_string() +
                      "` is a link or not a folder, and brace writes only into plain folders; "
                      "replace it with a folder or move it away");
    }

    EXPECT_TRUE(fs::is_empty(outside.path()));
}

TEST(FileTransaction, RefusesAFileWhereAFolderShouldBeBeforeWritingAnything) {
    const TempDir temp;
    write_file(temp.path() / "cmake", "not a folder");
    DiskFileWriter disk;
    FileTransaction transaction(disk, temp.path());
    transaction.add_new_file("README.md", "readme");
    transaction.add_new_file(fs::path("cmake") / "Helpers.cmake", "helpers");

    EXPECT_THROW(transaction.commit(), Error);

    EXPECT_EQ(snapshot_tree(temp.path()), (Tree{{"cmake", "not a folder"}}));
}

} // namespace
} // namespace brace
