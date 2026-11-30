#include "bracelib/template_render.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

namespace {

constexpr std::string_view marker = "@@";
constexpr std::string_view dot_prefix = "dot-";

constexpr std::string_view key_characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

// The KEY of an @@KEY@@ at the start of `text`, or nothing when `text` does not start with one.
[[nodiscard]] std::optional<std::string_view> leading_key(std::string_view text) noexcept {
    if (!text.starts_with(marker)) {
        return std::nullopt;
    }
    const std::string_view rest = text.substr(marker.size());
    const std::string_view key = rest.substr(0, rest.find_first_not_of(key_characters));
    const bool starts_with_letter = !key.empty() && key.front() >= 'A' && key.front() <= 'Z';
    if (!starts_with_letter || !rest.substr(key.size()).starts_with(marker)) {
        return std::nullopt;
    }
    return key;
}

[[nodiscard]] std::size_t reference_length(std::string_view key) noexcept {
    return key.size() + (2 * marker.size());
}

[[nodiscard]] const std::string& value_of(const TemplateVars& vars, std::string_view key,
                                          int line_number) {
    const auto found = vars.find(key);
    if (found == vars.end()) {
        throw Error("unknown template variable @@" + std::string(key) + "@@ on line " +
                    std::to_string(line_number));
    }
    return found->second;
}

// True when the line is exactly one @@KEY@@ whose value is empty, so the whole line goes.
[[nodiscard]] bool is_empty_variable_line(std::string_view line, const TemplateVars& vars,
                                          int line_number) {
    const std::optional<std::string_view> key = leading_key(line);
    return key && reference_length(*key) == line.size() &&
           value_of(vars, *key, line_number).empty();
}

[[nodiscard]] std::string render_line(std::string_view line, const TemplateVars& vars,
                                      int line_number) {
    std::string rendered;
    std::size_t position = 0;
    for (std::size_t found = line.find(marker); found != std::string_view::npos;
         found = line.find(marker, position)) {
        rendered.append(line.substr(position, found - position));
        const std::optional<std::string_view> key = leading_key(line.substr(found));
        if (!key) {
            throw Error("\"@@\" on line " + std::to_string(line_number) +
                        " does not start a template variable such as @@NAME@@");
        }
        rendered.append(value_of(vars, *key, line_number));
        position = found + reference_length(*key);
    }
    rendered.append(line.substr(position));
    return rendered;
}

[[nodiscard]] bool is_unsafe_segment(std::string_view segment) noexcept {
    return segment.empty() || segment == "." || segment == ".." ||
           segment.find_first_of("/\\:") != std::string_view::npos;
}

[[nodiscard]] std::string render_path_segment(std::string_view segment, const TemplateVars& vars) {
    std::string rendered;
    std::string_view text = segment;
    if (text.starts_with(dot_prefix)) {
        rendered = ".";
        text.remove_prefix(dot_prefix.size());
    }
    rendered += render_template(text, vars);
    if (is_unsafe_segment(rendered)) {
        throw Error("template path segment \"" + std::string(segment) + "\" renders to \"" +
                    rendered + "\", which is not a file or folder name");
    }
    return rendered;
}

} // namespace

std::string render_template(std::string_view text, const TemplateVars& vars) {
    std::string rendered;
    rendered.reserve(text.size());
    int line_number = 0;
    while (!text.empty()) {
        ++line_number;
        const std::size_t newline = text.find('\n');
        const std::size_t line_end = newline == std::string_view::npos ? text.size() : newline;
        const std::size_t next_line = newline == std::string_view::npos ? text.size() : newline + 1;
        const std::string_view line = text.substr(0, line_end);
        if (!is_empty_variable_line(line, vars, line_number)) {
            rendered += render_line(line, vars, line_number);
            rendered += text.substr(line_end, next_line - line_end);
        }
        text.remove_prefix(next_line);
    }
    return rendered;
}

std::filesystem::path render_template_path(std::string_view relative, const TemplateVars& vars) {
    std::filesystem::path rendered;
    std::size_t start = 0;
    while (start <= relative.size()) {
        const std::size_t slash = relative.find('/', start);
        const std::size_t end = slash == std::string_view::npos ? relative.size() : slash;
        rendered /= path_from_utf8(render_path_segment(relative.substr(start, end - start), vars));
        start = end + 1;
    }
    return rendered;
}

} // namespace brace
