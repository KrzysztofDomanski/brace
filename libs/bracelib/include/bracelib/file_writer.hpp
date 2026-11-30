#pragma once

#include <filesystem>
#include <string_view>

namespace brace {

// The narrow boundary for every write brace makes, so tests can inject failures part way through.
class FileWriter {
public:
    virtual ~FileWriter() = default;

    // Creates one directory level; the parent must exist. Throws if the directory already exists,
    // so rollback never removes a directory brace did not create.
    virtual void create_directory(const std::filesystem::path& path) = 0;
    // Creates the file exclusively (CREATE_NEW, O_CREAT | O_EXCL) and throws if anything, a
    // symlink included, already exists at `path`. Checking first and then writing would let a
    // file or link planted in between be overwritten or written through.
    virtual void write_new_file(const std::filesystem::path& path, std::string_view content) = 0;
    // Writes a temporary file next to `path`, created exclusively under an unpredictable name,
    // then renames it over `path`.
    virtual void replace_file(const std::filesystem::path& path, std::string_view content) = 0;
    virtual void remove_file(const std::filesystem::path& path) = 0;
    virtual void remove_empty_directory(const std::filesystem::path& path) = 0;

protected:
    FileWriter() = default;
    FileWriter(const FileWriter&) = default;
    FileWriter(FileWriter&&) = default;
    FileWriter& operator=(const FileWriter&) = default;
    FileWriter& operator=(FileWriter&&) = default;
};

} // namespace brace
