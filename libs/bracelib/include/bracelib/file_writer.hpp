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
    // file or link planted in between be overwritten or written through. When writing the
    // content fails, the half-written file is removed again before the error is thrown.
    virtual void write_new_file(const std::filesystem::path& path, std::string_view content) = 0;
    // Writes a temporary file next to `path`, created exclusively under an unpredictable name,
    // gives it the permissions `path` has, then renames it over `path`. Throws if `path` is a
    // link or anything but a regular file; a missing `path` is created.
    virtual void replace_file(const std::filesystem::path& path, std::string_view content) = 0;
    // Removes a file or a link (never what a link points to). Nothing at `path` is not an error.
    virtual void remove_file(const std::filesystem::path& path) = 0;
    // Removes an empty directory. Throws if it is not empty or is a link to one. Nothing at `path`
    // is not an error.
    virtual void remove_empty_directory(const std::filesystem::path& path) = 0;

protected:
    FileWriter() = default;
    FileWriter(const FileWriter&) = default;
    FileWriter(FileWriter&&) = default;
    FileWriter& operator=(const FileWriter&) = default;
    FileWriter& operator=(FileWriter&&) = default;
};

// Writes to the real file system, byte for byte, so LF line endings stay LF on Windows. Errors
// are brace::Error naming the path.
class DiskFileWriter final : public FileWriter {
public:
    void create_directory(const std::filesystem::path& path) override;
    void write_new_file(const std::filesystem::path& path, std::string_view content) override;
    void replace_file(const std::filesystem::path& path, std::string_view content) override;
    void remove_file(const std::filesystem::path& path) override;
    void remove_empty_directory(const std::filesystem::path& path) override;
};

} // namespace brace
