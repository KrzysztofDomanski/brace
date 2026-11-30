#include "bracelib/tools.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

// Same order as the default PATHEXT, so `name.com` is tried before `name.exe`.
constexpr std::array<std::string_view, 2> windows_program_extensions{".com", ".exe"};

std::string ascii_lower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return lower;
}

bool is_windows_program_extension(std::string_view extension) {
    return std::ranges::find(windows_program_extensions, ascii_lower(extension)) !=
           windows_program_extensions.end();
}

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    for (;;) {
        const std::size_t end = text.find(separator);
        parts.push_back(text.substr(0, end));
        if (end == std::string_view::npos) {
            return parts;
        }
        text.remove_prefix(end + 1);
    }
}

// The PATHEXT entries brace may run, in PATHEXT's order. Anything else PATHEXT lists (.bat, .cmd,
// .js...) would run through an interpreter that parses the arguments again.
std::vector<std::string> windows_extensions(const Environment& env) {
    std::vector<std::string> extensions;
    const std::string pathext = env.get("PATHEXT").value_or("");
    for (const std::string_view entry : split(pathext, ';')) {
        std::string extension = ascii_lower(entry);
        if (is_windows_program_extension(extension) &&
            std::ranges::find(extensions, extension) == extensions.end()) {
            extensions.push_back(std::move(extension));
        }
    }
    if (extensions.empty()) {
        extensions.assign(windows_program_extensions.begin(), windows_program_extensions.end());
    }
    return extensions;
}

bool is_bare_name(const std::filesystem::path& name) {
    return !name.has_root_path() && !name.has_parent_path() && name.has_filename();
}

// Windows allows a PATH entry in double quotes, for folders whose names contain `;`.
std::string_view without_quotes(std::string_view entry) noexcept {
    if (entry.size() >= 2 && entry.front() == '"' && entry.back() == '"') {
        return entry.substr(1, entry.size() - 2);
    }
    return entry;
}

class ToolSearch {
public:
    ToolSearch(const Environment& env, HostOs os) : env_(&env), os_(os) {
        if (os_ == HostOs::windows) {
            extensions_ = windows_extensions(env);
        }
    }

    // The first file `base` stands for that exists and may be run: `base` itself, or on Windows
    // `base` with each allowed extension when it has none of them.
    [[nodiscard]] std::optional<std::filesystem::path>
    first_runnable(const std::filesystem::path& base) const {
        for (const std::filesystem::path& candidate : candidates(base)) {
            if (is_runnable(candidate)) {
                return candidate;
            }
        }
        return std::nullopt;
    }

    // Absolute PATH entries in order. Empty and relative entries would mean the current
    // directory, so they are skipped.
    [[nodiscard]] std::vector<std::filesystem::path> search_directories() const {
        const char separator = os_ == HostOs::windows ? ';' : ':';
        std::vector<std::filesystem::path> directories;
        const std::string path_variable = env_->get("PATH").value_or("");
        for (std::string_view entry : split(path_variable, separator)) {
            if (os_ == HostOs::windows) {
                entry = without_quotes(entry);
            }
            if (entry.empty() || !is_valid_utf8(entry) ||
                entry.find('\0') != std::string_view::npos) {
                continue;
            }
            std::filesystem::path directory = path_from_utf8(entry);
            if (directory.is_absolute()) {
                directories.push_back(std::move(directory));
            }
        }
        return directories;
    }

private:
    [[nodiscard]] std::vector<std::filesystem::path>
    candidates(const std::filesystem::path& base) const {
        if (os_ != HostOs::windows ||
            is_windows_program_extension(utf8_from_path(base.extension()))) {
            return {base};
        }
        std::vector<std::filesystem::path> candidates;
        for (const std::string& extension : extensions_) {
            std::filesystem::path candidate = base;
            candidate += path_from_utf8(extension);
            candidates.push_back(std::move(candidate));
        }
        return candidates;
    }

    [[nodiscard]] bool is_runnable(const std::filesystem::path& file) const {
        std::error_code error;
        const std::filesystem::file_status status = std::filesystem::status(file, error);
        if (error || !std::filesystem::is_regular_file(status)) {
            return false;
        }
        if (os_ == HostOs::windows) {
            return true;
        }
        constexpr auto any_execute = std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::group_exec |
                                     std::filesystem::perms::others_exec;
        return (status.permissions() & any_execute) != std::filesystem::perms::none;
    }

    const Environment* env_;
    HostOs os_;
    std::vector<std::string> extensions_;
};

} // namespace

std::optional<std::filesystem::path> PathToolFinder::find(std::string_view name) const {
    if (name.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path program = path_from_utf8(name);
    const ToolSearch search(*env_, os_);
    if (program.is_absolute()) {
        return search.first_runnable(program);
    }
    if (!is_bare_name(program)) {
        return std::nullopt;
    }
    for (const std::filesystem::path& directory : search.search_directories()) {
        if (std::optional<std::filesystem::path> found =
                search.first_runnable(directory / program)) {
            return found;
        }
    }
    return std::nullopt;
}

bool is_bare_program_name(std::string_view name) {
    if (!is_valid_utf8(name) || name.find('\0') != std::string_view::npos) {
        return false;
    }
    return is_bare_name(path_from_utf8(name));
}

std::string tool_name_with_override(const Environment& env, std::string_view default_name,
                                    std::string_view override_variable) {
    std::optional<std::string> configured = env.get(override_variable);
    if (configured && !configured->empty()) {
        return *std::move(configured);
    }
    return std::string(default_name);
}

std::filesystem::path require_tool(const ToolFinder& tools, std::string_view name,
                                   std::string_view install_hint) {
    std::optional<std::filesystem::path> found = tools.find(name);
    if (!found) {
        throw Error(std::string(name) + " not found; " + std::string(install_hint));
    }
    return *std::move(found);
}

} // namespace brace
