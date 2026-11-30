#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "support/failing_file_writer.hpp"
#include "support/fake_tool_finder.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

// Records each call so the tests can see which ones reached the wrapped writer.
class RecordingFileWriter final : public brace::FileWriter {
public:
    void create_directory(const std::filesystem::path& path) override {
        record("create_directory", path);
    }
    void write_new_file(const std::filesystem::path& path, std::string_view /*content*/) override {
        record("write_new_file", path);
    }
    void replace_file(const std::filesystem::path& path, std::string_view /*content*/) override {
        record("replace_file", path);
    }
    void remove_file(const std::filesystem::path& path) override { record("remove_file", path); }
    void remove_empty_directory(const std::filesystem::path& path) override {
        record("remove_empty_directory", path);
    }

    [[nodiscard]] const std::vector<std::string>& calls() const { return calls_; }

private:
    void record(std::string_view operation, const std::filesystem::path& path) {
        calls_.push_back(std::string(operation) + " " + path.generic_string());
    }

    std::vector<std::string> calls_;
};

TEST(TempDir, CreatesAnEmptyDirectory) {
    const brace::TempDir temp;

    EXPECT_TRUE(std::filesystem::is_directory(temp.path()));
    EXPECT_TRUE(std::filesystem::is_empty(temp.path()));
}

TEST(TempDir, RemovesTheDirectoryAndItsContents) {
    std::filesystem::path path;
    {
        const brace::TempDir temp;
        path = temp.path();
        std::filesystem::create_directory(path / "sub");
        std::ofstream{path / "sub" / "file.txt"} << "content";
    }

    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(TempDir, GivesEachInstanceItsOwnDirectory) {
    const brace::TempDir first;
    const brace::TempDir second;

    EXPECT_NE(first.path(), second.path());
}

TEST(FailingFileWriter, ForwardsCallsBeforeTheFailingOne) {
    RecordingFileWriter inner;
    brace::FailingFileWriter writer{inner, 3};

    writer.create_directory("a");
    writer.write_new_file("a/b.txt", "text");

    EXPECT_EQ(inner.calls(),
              (std::vector<std::string>{"create_directory a", "write_new_file a/b.txt"}));
    EXPECT_EQ(writer.calls(), 2);
}

TEST(FailingFileWriter, ThrowsOnTheNthCallWithoutForwardingIt) {
    RecordingFileWriter inner;
    brace::FailingFileWriter writer{inner, 2};
    writer.create_directory("a");

    EXPECT_THROW(writer.replace_file("a/b.txt", "text"), brace::Error);
    EXPECT_EQ(inner.calls(), (std::vector<std::string>{"create_directory a"}));
}

TEST(FailingFileWriter, ForwardsCallsAfterTheFailingOne) {
    RecordingFileWriter inner;
    brace::FailingFileWriter writer{inner, 1};
    EXPECT_THROW(writer.write_new_file("a.txt", "text"), brace::Error);

    writer.remove_file("a.txt");
    writer.remove_empty_directory("a");

    EXPECT_EQ(inner.calls(),
              (std::vector<std::string>{"remove_file a.txt", "remove_empty_directory a"}));
}

TEST(FakeToolFinder, FindsOnlyAddedTools) {
    brace::FakeToolFinder tools;
    tools.add("cmake", "/usr/bin/cmake");

    EXPECT_EQ(tools.find("cmake"), std::filesystem::path("/usr/bin/cmake"));
    EXPECT_EQ(tools.find("ninja"), std::nullopt);
}

} // namespace
