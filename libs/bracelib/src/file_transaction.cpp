#include "bracelib/file_transaction.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <exception>
#include <functional>
#include <ranges>
#include <system_error>
#include <utility>

namespace brace {

namespace {

std::string joined_paths(const std::vector<std::filesystem::path>& paths) {
    std::string joined;
    for (const std::filesystem::path& path : paths) {
        if (!joined.empty()) {
            joined += ", ";
        }
        joined += generic_utf8_from_path(path);
    }
    return joined;
}

// Runs one undo step and says whether it worked. A failed step must not stop the rollback, so
// the other steps still run; the caller reports the path instead.
[[nodiscard]] bool try_undo(const std::function<void()>& step) {
    try {
        step();
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

} // namespace

bool entry_exists(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::symlink_status(path, error).type() !=
           std::filesystem::file_type::not_found;
}

FileTransaction::FileTransaction(FileWriter& writer, std::filesystem::path root)
    : writer_(&writer), root_(std::move(root)) {}

void FileTransaction::add_new_file(const std::filesystem::path& relative, std::string content) {
    new_files_.push_back({.relative = relative, .content = std::move(content)});
}

void FileTransaction::add_replacement(const std::filesystem::path& relative, std::string original,
                                      std::string updated) {
    replacements_.push_back(
        {.relative = relative, .original = std::move(original), .updated = std::move(updated)});
}

std::vector<std::filesystem::path> FileTransaction::new_file_paths() const {
    std::vector<std::filesystem::path> paths;
    paths.reserve(new_files_.size());
    for (const NewFile& file : new_files_) {
        paths.push_back(file.relative);
    }
    return paths;
}

std::vector<std::filesystem::path> FileTransaction::replaced_paths() const {
    std::vector<std::filesystem::path> paths;
    paths.reserve(replacements_.size());
    for (const Replacement& replacement : replacements_) {
        paths.push_back(replacement.relative);
    }
    return paths;
}

void FileTransaction::commit() {
    refuse_existing_files();
    refuse_linked_folders();
    // The rollback runs after the handler ends, and the error is rethrown from there: clang's
    // AddressSanitizer on Windows aborts on a throw inside a catch block.
    std::exception_ptr failure;
    std::string failure_message;
    try {
        apply();
    } catch (const std::exception& error) {
        failure = std::current_exception();
        failure_message = error.what();
    }
    if (!failure) {
        return;
    }
    const std::vector<std::filesystem::path> not_undone = roll_back();
    if (!not_undone.empty()) {
        throw Error(failure_message + "; could not undo the changes to " +
                    joined_paths(not_undone) + ", so check them by hand");
    }
    std::rethrow_exception(failure);
}

void FileTransaction::refuse_existing_files() const {
    for (const NewFile& file : new_files_) {
        const std::filesystem::path path = root_ / file.relative;
        if (entry_exists(path)) {
            throw Error(generic_utf8_from_path(path) +
                        " already exists and brace never overwrites files; move it away first");
        }
    }
}

// The root itself is the caller's choice and may be reached through a link; only the folders
// below it are checked.
void FileTransaction::refuse_linked_folders() const {
    for (const NewFile& file : new_files_) {
        std::filesystem::path folder = root_;
        for (const std::filesystem::path& segment : file.relative.parent_path()) {
            folder /= segment;
            std::error_code error;
            const std::filesystem::file_type type =
                std::filesystem::symlink_status(folder, error).type();
            if (type == std::filesystem::file_type::not_found) {
                break;
            }
            if (type != std::filesystem::file_type::directory) {
                throw Error("`" + generic_utf8_from_path(folder) +
                            "` is a link or not a folder, and brace writes only into plain "
                            "folders; replace it with a folder or move it away");
            }
        }
    }
}

void FileTransaction::apply() {
    for (const NewFile& file : new_files_) {
        const std::filesystem::path path = root_ / file.relative;
        create_missing_directories(path.parent_path());
        writer_->write_new_file(path, file.content);
        created_files_.push_back(path);
    }
    for (const Replacement& replacement : replacements_) {
        writer_->replace_file(root_ / replacement.relative, replacement.updated);
        ++replaced_count_;
    }
}

void FileTransaction::create_missing_directories(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> missing;
    for (std::filesystem::path current = folder; !entry_exists(current);
         current = current.parent_path()) {
        missing.push_back(current);
        if (current == current.parent_path()) {
            break;
        }
    }
    for (const std::filesystem::path& directory : std::views::reverse(missing)) {
        writer_->create_directory(directory);
        created_directories_.push_back(directory);
    }
}

std::vector<std::filesystem::path> FileTransaction::roll_back() const {
    std::vector<std::filesystem::path> not_undone;
    for (std::size_t index = replaced_count_; index > 0; --index) {
        const Replacement& replacement = replacements_.at(index - 1);
        const std::filesystem::path path = root_ / replacement.relative;
        if (!try_undo([&] { writer_->replace_file(path, replacement.original); })) {
            not_undone.push_back(path);
        }
    }
    for (const std::filesystem::path& file : std::views::reverse(created_files_)) {
        if (!try_undo([&] { writer_->remove_file(file); })) {
            not_undone.push_back(file);
        }
    }
    for (const std::filesystem::path& directory : std::views::reverse(created_directories_)) {
        if (!try_undo([&] { writer_->remove_empty_directory(directory); })) {
            not_undone.push_back(directory);
        }
    }
    return not_undone;
}

} // namespace brace
