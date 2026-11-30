#include "bracelib/cmake_edit.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>

namespace brace {

namespace {

constexpr std::string_view whitespace = " \t\r\n";
constexpr std::string_view add_subdirectory_command = "add_subdirectory";

// The lines of `text`, each with its line ending.
std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t newline = text.find('\n');
        const std::size_t length = newline == std::string_view::npos ? text.size() : newline + 1;
        lines.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return lines;
}

std::string_view trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(whitespace);
    return text.substr(first, last - first + 1);
}

std::string_view without_trailing_slashes(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') {
        path.remove_suffix(1);
    }
    return path;
}

// CMake command names ignore case: ADD_SUBDIRECTORY(x) is the same command.
bool starts_with_command(std::string_view line, std::string_view command) {
    return line.size() >= command.size() &&
           std::ranges::equal(line.substr(0, command.size()), command, {}, to_lower_ascii);
}

std::string read_quoted_argument(std::string_view rest) {
    std::string argument;
    for (std::size_t i = 1; i < rest.size() && rest.at(i) != '"'; ++i) {
        if (rest.at(i) == '\\' && i + 1 < rest.size()) {
            ++i;
        }
        argument += rest.at(i);
    }
    return argument;
}

// The first argument of an add_subdirectory() line, or nullopt for any other line.
std::optional<std::string> subdirectory_argument(std::string_view line) {
    std::string_view rest = trim(line);
    if (!starts_with_command(rest, add_subdirectory_command)) {
        return std::nullopt;
    }
    rest = trim(rest.substr(add_subdirectory_command.size()));
    if (!rest.starts_with('(')) {
        return std::nullopt;
    }
    rest = trim(rest.substr(1));
    if (rest.starts_with('"')) {
        return read_quoted_argument(rest);
    }
    const std::size_t end = rest.find_first_of(" \t)");
    return std::string(rest.substr(0, end));
}

bool is_plain_argument_char(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-' || c == '.' || c == '/';
}

// `path` as one CMake argument: unquoted when that is unambiguous, else a quoted argument with
// the characters CMake would interpret escaped.
std::string cmake_argument(std::string_view path) {
    if (!path.empty() && std::ranges::all_of(path, is_plain_argument_char)) {
        return std::string(path);
    }
    std::string quoted = "\"";
    for (const char c : path) {
        if (c == '"' || c == '\\' || c == '$') {
            quoted += '\\';
        }
        quoted += c;
    }
    return quoted + "\"";
}

std::string quoted_line(std::string_view line) {
    return "`" + std::string(line) + "`";
}

constexpr std::string_view marker_place_text = "add_subdirectory() lines for apps/ and libs/";

[[noreturn]] void throw_missing_markers(bool begin_missing, bool end_missing) {
    const std::string marker_place(marker_place_text);
    const std::string begin = quoted_line(members_begin_marker);
    const std::string end = quoted_line(members_end_marker);
    if (begin_missing && end_missing) {
        throw Error("CMakeLists.txt is missing the lines " + begin + " and " + end +
                    "; add them back above and below the " + marker_place);
    }
    if (begin_missing) {
        throw Error("CMakeLists.txt is missing the line " + begin + "; add it back above the " +
                    marker_place + ", and " + end + " below them");
    }
    throw Error("CMakeLists.txt is missing the line " + end + "; add it back below the " +
                marker_place + ", and " + begin + " above them");
}

struct BlockBounds {
    std::size_t begin = 0; // index of the begin marker line
    std::size_t end = 0;   // index of the end marker line
};

BlockBounds find_block(const std::vector<std::string_view>& lines) {
    const std::string marker_place(marker_place_text);
    std::vector<std::size_t> begins;
    std::vector<std::size_t> ends;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string_view line = trim(lines.at(i));
        if (line == members_begin_marker) {
            begins.push_back(i);
        } else if (line == members_end_marker) {
            ends.push_back(i);
        }
    }
    if (begins.empty() || ends.empty()) {
        throw_missing_markers(begins.empty(), ends.empty());
    }
    if (begins.size() > 1) {
        throw Error("CMakeLists.txt has the line " + quoted_line(members_begin_marker) +
                    " more than once; keep only the one above the " + marker_place);
    }
    if (ends.size() > 1) {
        throw Error("CMakeLists.txt has the line " + quoted_line(members_end_marker) +
                    " more than once; keep only the one below the " + marker_place);
    }
    if (ends.front() < begins.front()) {
        throw Error("CMakeLists.txt has " + quoted_line(members_end_marker) + " above " +
                    quoted_line(members_begin_marker) + "; put the begin line above the " +
                    marker_place + " and the end line below them");
    }
    return {.begin = begins.front(), .end = ends.front()};
}

bool lists_path(const std::vector<std::string>& paths, std::string_view path) {
    return std::ranges::any_of(paths, [&](const std::string& candidate) {
        return without_trailing_slashes(candidate) == path;
    });
}

// Index of the line the new add_subdirectory() goes before.
std::size_t insertion_index(const std::vector<std::string_view>& lines, BlockBounds block,
                            const BlockEntry& entry,
                            const std::vector<std::string>& library_paths) {
    const std::string_view new_path = without_trailing_slashes(entry.path);
    std::size_t after_last_library = block.begin + 1;
    for (std::size_t i = block.begin + 1; i < block.end; ++i) {
        const std::optional<std::string> path = subdirectory_argument(lines.at(i));
        if (!path) {
            continue;
        }
        const std::string_view existing = without_trailing_slashes(*path);
        if (existing == new_path) {
            throw Error("CMakeLists.txt already has add_subdirectory(" + std::string(new_path) +
                        ") between the brace:members lines; remove it or choose another path");
        }
        if (lists_path(library_paths, existing)) {
            after_last_library = i + 1;
        }
    }
    return entry.is_library ? after_last_library : block.end;
}

} // namespace

std::string add_member_to_block(std::string_view cmake_text, const BlockEntry& entry,
                                const std::vector<std::string>& library_paths) {
    const std::vector<std::string_view> lines = split_lines(cmake_text);
    const BlockBounds block = find_block(lines);
    const std::size_t index = insertion_index(lines, block, entry, library_paths);
    const std::string_view line_ending = lines.at(block.begin).ends_with("\r\n") ? "\r\n" : "\n";
    const std::string new_line =
        "add_subdirectory(" + cmake_argument(entry.path) + ")" + std::string(line_ending);

    std::string edited;
    edited.reserve(cmake_text.size() + new_line.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i == index) {
            edited += new_line;
        }
        edited += lines.at(i);
    }
    return edited;
}

} // namespace brace
