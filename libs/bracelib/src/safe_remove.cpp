#include "bracelib/safe_remove.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/file_tree.hpp"
#include "bracelib/names.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"

#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace brace {

namespace {

std::string shown_from_root(const Workspace& workspace, const std::filesystem::path& path) {
    return generic_utf8_from_path(path.lexically_relative(workspace.root));
}

std::filesystem::path resolved(const Workspace& workspace, const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::path result = std::filesystem::weakly_canonical(path, error);
    if (error) {
        throw Error("could not resolve " + shown_from_root(workspace, path) + ": " +
                    describe_system_error(error));
    }
    return result;
}

void refuse_unsafe_build_folder(const Workspace& workspace, const std::filesystem::path& build) {
    const std::filesystem::file_type type = type_without_following(build, workspace.root);
    if (type == std::filesystem::file_type::not_found ||
        type == std::filesystem::file_type::directory) {
        return;
    }
    throw Error(shown_from_root(workspace, build) +
                " is a link, a junction or a file, not a folder; `brace clean` only deletes a "
                "real build folder, so remove it yourself if you mean to");
}

void refuse_linked_build_folder(const Workspace& workspace, const std::filesystem::path& folder) {
    const std::filesystem::file_type type = type_without_following(folder, workspace.root);
    if (type == std::filesystem::file_type::not_found ||
        type == std::filesystem::file_type::directory) {
        return;
    }
    throw Error(shown_from_root(workspace, folder) +
                " is a link, a junction or a file, not a folder; brace writes and deletes only "
                "inside real build folders, so remove it and run the command again");
}

constexpr std::string_view delete_by_hand_hint =
    "so `brace clean` deleted nothing; delete it yourself through its full path with the "
    "`\\\\?\\` prefix, then run `brace clean` again";

// `build\...` reaches Windows as `build`, so inspecting it would see the plain folder while
// listing it would follow a junction named `...` out of the build. A name such as `NUL` reaches
// the device instead of the entry. Such names are refused before they are passed to the system.
void refuse_name_windows_rewrites(const Workspace& workspace, const std::filesystem::path& path) {
    if (!names_rewritten_by_windows) {
        return;
    }
    const std::string name = utf8_from_path(path.filename());
    if (ends_in_dot_or_space(name)) {
        throw Error(shown_from_root(workspace, path) +
                    " ends in a dot or a space, which Windows drops, " +
                    std::string(delete_by_hand_hint));
    }
    if (is_windows_device_name(name)) {
        throw Error(shown_from_root(workspace, path) + " has a name Windows keeps for a device, " +
                    std::string(delete_by_hand_hint));
    }
}

// A preset named like a device has no build folder Windows can reach, so asking to clean it is a
// typing mistake rather than a folder to refuse.
void refuse_device_preset(std::string_view preset) {
    if (names_rewritten_by_windows && is_windows_device_name(preset)) {
        throw UsageError("`" + std::string(preset) +
                         "` is a name Windows keeps for a device, so no preset can use it; "
                         "check the --profile value");
    }
}

struct Removal {
    std::filesystem::path path;
    bool is_folder = false;
};

// Everything below `folder`, each entry after everything inside it. The whole tree is listed
// before anything is deleted, so a refused name leaves it untouched.
std::vector<Removal> removals_below(const Workspace& workspace,
                                    const std::filesystem::path& folder) {
    std::vector<Removal> removals;
    for (const std::filesystem::path& entry : entries_of(folder, workspace.root)) {
        refuse_name_windows_rewrites(workspace, entry);
        if (type_without_following(entry, workspace.root) !=
            std::filesystem::file_type::directory) {
            removals.push_back({.path = entry, .is_folder = false});
            continue;
        }
        std::vector<Removal> inside = removals_below(workspace, entry);
        removals.insert(removals.end(), std::make_move_iterator(inside.begin()),
                        std::make_move_iterator(inside.end()));
        removals.push_back({.path = entry, .is_folder = true});
    }
    return removals;
}

} // namespace

std::filesystem::path clean_target(const Workspace& workspace,
                                   const std::optional<std::string>& preset) {
    if (preset) {
        validate_preset_name(*preset);
        refuse_device_preset(*preset);
    }
    std::filesystem::path build = build_root(workspace);
    refuse_unsafe_build_folder(workspace, build);
    if (!preset) {
        return build;
    }
    const std::filesystem::path target = preset_build_dir(workspace, *preset);
    if (!is_strictly_inside(resolved(workspace, target), resolved(workspace, build))) {
        throw Error(shown_from_root(workspace, target) + " points outside " +
                    shown_from_root(workspace, build) +
                    "; `brace clean` only deletes inside the build folder, so remove the link "
                    "yourself");
    }
    return target;
}

std::filesystem::path real_build_folder(const Workspace& workspace, std::string_view preset,
                                        const std::filesystem::path& below) {
    std::filesystem::path folder = build_root(workspace);
    refuse_linked_build_folder(workspace, folder);
    folder /= path_from_utf8(preset);
    refuse_linked_build_folder(workspace, folder);
    for (const std::filesystem::path& name : below) {
        folder /= name;
        refuse_linked_build_folder(workspace, folder);
    }
    return folder;
}

void remove_files_with_extension(FileWriter& files, const Workspace& workspace,
                                 const std::filesystem::path& folder, std::string_view extension) {
    if (type_without_following(folder, workspace.root) != std::filesystem::file_type::directory) {
        return;
    }
    for (const Removal& removal : removals_below(workspace, folder)) {
        if (!removal.is_folder && utf8_from_path(removal.path.extension()) == extension) {
            files.remove_file(removal.path);
        }
    }
}

void remove_tree(FileWriter& files, const Workspace& workspace,
                 const std::filesystem::path& folder) {
    refuse_name_windows_rewrites(workspace, folder);
    const std::filesystem::file_type type = type_without_following(folder, workspace.root);
    if (type == std::filesystem::file_type::not_found) {
        return;
    }
    if (type != std::filesystem::file_type::directory) {
        files.remove_file(folder);
        return;
    }
    for (const Removal& removal : removals_below(workspace, folder)) {
        if (removal.is_folder) {
            files.remove_empty_directory(removal.path);
        } else {
            files.remove_file(removal.path);
        }
    }
    files.remove_empty_directory(folder);
}

} // namespace brace
