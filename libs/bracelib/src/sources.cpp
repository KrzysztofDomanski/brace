#include "bracelib/sources.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/names.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/safe_remove.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

// Win32 drops a trailing dot or space from a name and opens a device for names such as `nul`,
// so on Windows such an entry would reach a different file than the one listed.
constexpr bool names_rewritten_by_windows = std::filesystem::path::preferred_separator == '\\';

bool is_name_windows_rewrites(const std::filesystem::path& entry) {
    if (!names_rewritten_by_windows) {
        return false;
    }
    const std::string name = utf8_from_path(entry.filename());
    return name.ends_with('.') || name.ends_with(' ') || is_windows_device_name(name);
}

// symlink_status reports symbolic links and Windows junctions as their own types, so `directory`
// and `regular` here are only real folders and files.
std::filesystem::file_type type_without_following(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::symlink_status(path, error).type();
}

bool has_source_extension(const std::filesystem::path& file) {
    const std::string extension = utf8_from_path(file.extension());
    return std::ranges::find(source_extensions, std::string_view(extension)) !=
           source_extensions.end();
}

std::filesystem::path resolved_or_itself(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::path resolved = std::filesystem::weakly_canonical(path, error);
    return error ? path : resolved;
}

class SourceCollector final {
public:
    explicit SourceCollector(const Workspace& workspace)
        : workspace_(&workspace), resolved_root_(resolved_or_itself(workspace.root)),
          resolved_build_(resolved_or_itself(build_root(workspace))) {}

    void collect_member(const Member& member) {
        // A member listed under build/ would have its files deleted by `brace clean`; they are
        // build output, not sources.
        if (member.path.empty() || *member.path.begin() == path_from_utf8(build_folder_name)) {
            return;
        }
        const std::filesystem::path folder = workspace_->root / member.path;
        if (!is_source_location(folder)) {
            return;
        }
        for (const std::string_view name : source_folders) {
            const std::filesystem::path sources = folder / path_from_utf8(name);
            if (is_source_location(sources)) {
                collect_folder(sources);
            }
        }
    }

    [[nodiscard]] std::vector<std::filesystem::path> sorted_files() && {
        std::ranges::sort(files_);
        files_.erase(std::ranges::unique(files_).begin(), files_.end());
        return std::move(files_);
    }

private:
    // A real folder (not a link itself) that, with every link on the way to it resolved, lies
    // inside the workspace and outside build/. A member path may pass through a link that stays
    // inside the root, such as `libs` linked to `build/_deps`, and fmt -i or lint --fix would then
    // rewrite fetched dependencies.
    [[nodiscard]] bool is_source_location(const std::filesystem::path& folder) const {
        if (type_without_following(folder) != std::filesystem::file_type::directory) {
            return false;
        }
        const std::filesystem::path resolved = resolved_or_itself(folder);
        return is_strictly_inside(resolved, resolved_root_) && resolved != resolved_build_ &&
               !is_strictly_inside(resolved, resolved_build_);
    }

    void collect_folder(const std::filesystem::path& folder) {
        for (const std::filesystem::path& entry : entries_of(folder)) {
            if (is_name_windows_rewrites(entry)) {
                continue;
            }
            const std::filesystem::file_type type = type_without_following(entry);
            if (type == std::filesystem::file_type::directory) {
                collect_folder(entry);
            } else if (type == std::filesystem::file_type::regular && has_source_extension(entry)) {
                files_.push_back(entry);
            }
        }
    }

    [[nodiscard]] std::vector<std::filesystem::path>
    entries_of(const std::filesystem::path& folder) const {
        std::vector<std::filesystem::path> entries;
        std::error_code error;
        std::filesystem::directory_iterator iterator(folder, error);
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            entries.push_back(iterator->path());
            iterator.increment(error);
        }
        if (error) {
            throw Error("could not list " +
                        generic_utf8_from_path(folder.lexically_relative(workspace_->root)) + ": " +
                        describe_system_error(error));
        }
        return entries;
    }

    const Workspace* workspace_;
    std::filesystem::path resolved_root_;
    std::filesystem::path resolved_build_;
    std::vector<std::filesystem::path> files_;
};

} // namespace

std::vector<std::filesystem::path> member_sources(const Workspace& workspace, const Member* only) {
    SourceCollector collector(workspace);
    if (only != nullptr) {
        collector.collect_member(*only);
    } else {
        for (const Member& member : workspace.members) {
            collector.collect_member(member);
        }
    }
    return std::move(collector).sorted_files();
}

std::vector<std::string> file_arguments(const std::vector<std::filesystem::path>& files) {
    std::vector<std::string> arguments;
    arguments.reserve(files.size());
    for (const std::filesystem::path& file : files) {
        arguments.push_back(generic_utf8_from_path(file));
    }
    return arguments;
}

bool is_translation_unit(const std::filesystem::path& file) {
    const std::string extension = utf8_from_path(file.extension());
    return extension == ".c" || extension == ".cc" || extension == ".cpp" || extension == ".cxx";
}

std::vector<std::vector<std::string>> batch_arguments(const std::vector<std::string>& args,
                                                      std::size_t limit) {
    std::vector<std::vector<std::string>> batches;
    std::size_t length = 0;
    for (const std::string& arg : args) {
        if (!batches.empty()) {
            const std::size_t joined = length + 1 + arg.size();
            if (joined <= limit) {
                batches.back().push_back(arg);
                length = joined;
                continue;
            }
        }
        batches.push_back({arg});
        length = arg.size();
    }
    return batches;
}

} // namespace brace
