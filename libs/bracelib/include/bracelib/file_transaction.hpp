#pragma once

#include "bracelib/file_writer.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace brace {

// True when anything is at `path`: a file, a folder, or a link or junction, dangling or not. Links
// are not followed.
[[nodiscard]] bool entry_exists(const std::filesystem::path& path);

// A set of writes under one root folder that either all happen or leave the file system as it
// was: `new`, `init` and `add` never leave half a member behind (R2, R3, R7).
class FileTransaction final {
public:
    FileTransaction(FileWriter& writer, std::filesystem::path root);

    // A file that must not exist yet. `relative` is joined onto the root.
    void add_new_file(const std::filesystem::path& relative, std::string content);
    // An existing file whose text is now `original`, to be replaced by `updated`. On rollback the
    // file gets `original` back.
    void add_replacement(const std::filesystem::path& relative, std::string original,
                         std::string updated);

    // The planned paths relative to the root, in the order they were added, for --dry-run.
    [[nodiscard]] std::vector<std::filesystem::path> new_file_paths() const;
    [[nodiscard]] std::vector<std::filesystem::path> replaced_paths() const;

    // 1. Throws Error naming the first new file that already exists, or the first existing folder
    //    on the way to a new file that is a link, a junction or not a folder at all, before
    //    writing anything. Writing through a link would put files outside the folders the plan
    //    names.
    // 2. Creates each missing folder on the way to the new files (the root itself included),
    //    then writes the new files.
    // 3. Replaces each file through the writer (temporary file, then rename).
    // When a step fails, replaced files get their original text back, then the files and folders
    // this call created are removed, newest first, and the error is rethrown. Nothing that
    // existed before is removed. A failure during the rollback is added to the error's message.
    // Call it once.
    void commit();

private:
    struct NewFile {
        std::filesystem::path relative;
        std::string content;
    };
    struct Replacement {
        std::filesystem::path relative;
        std::string original;
        std::string updated;
    };
    void refuse_existing_files() const;
    void refuse_linked_folders() const;
    void apply();
    void create_missing_directories(const std::filesystem::path& folder);
    // Undoes what apply did and returns the paths it could not restore or remove.
    [[nodiscard]] std::vector<std::filesystem::path> roll_back() const;

    FileWriter* writer_;
    std::filesystem::path root_;
    std::vector<NewFile> new_files_;
    std::vector<Replacement> replacements_;
    // What commit has done so far, which is what roll_back undoes.
    std::vector<std::filesystem::path> created_directories_;
    std::vector<std::filesystem::path> created_files_;
    std::size_t replaced_count_ = 0;
};

} // namespace brace
