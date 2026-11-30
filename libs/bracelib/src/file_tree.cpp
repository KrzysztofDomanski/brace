#include "bracelib/file_tree.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/names.hpp"
#include "bracelib/utf8.hpp"

#include <string>
#include <system_error>

namespace brace {

namespace {

std::string shown_from(const std::filesystem::path& root, const std::filesystem::path& path) {
    return generic_utf8_from_path(path.lexically_relative(root));
}

} // namespace

bool ends_in_dot_or_space(std::string_view name) noexcept {
    return name.ends_with('.') || name.ends_with(' ');
}

bool is_name_windows_rewrites(std::string_view name) {
    return names_rewritten_by_windows &&
           (ends_in_dot_or_space(name) || is_windows_device_name(name));
}

std::filesystem::file_type type_without_following(const std::filesystem::path& path,
                                                  const std::filesystem::path& root) {
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::symlink_status(path, error).type();
    if (error && type != std::filesystem::file_type::not_found) {
        throw Error("could not inspect " + shown_from(root, path) + ": " +
                    describe_system_error(error));
    }
    return type;
}

std::vector<std::filesystem::path> entries_of(const std::filesystem::path& folder,
                                              const std::filesystem::path& root) {
    std::vector<std::filesystem::path> entries;
    std::error_code error;
    std::filesystem::directory_iterator iterator(folder, error);
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        entries.push_back(iterator->path());
        iterator.increment(error);
    }
    if (error) {
        throw Error("could not list " + shown_from(root, folder) + ": " +
                    describe_system_error(error));
    }
    return entries;
}

bool is_strictly_inside(const std::filesystem::path& path, const std::filesystem::path& folder) {
    const std::filesystem::path relative = path.lexically_relative(folder);
    return !relative.empty() && relative != "." && *relative.begin() != "..";
}

} // namespace brace
