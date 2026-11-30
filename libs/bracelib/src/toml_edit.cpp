#include "bracelib/toml_edit.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/toml.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <cstddef>
#include <variant>

namespace brace {

namespace {

constexpr std::size_t max_line_columns = 100;
constexpr std::string_view entry_indent = "    ";

// A TOML basic string. Control characters become \uXXXX escapes.
std::string toml_string(std::string_view value) {
    constexpr std::string_view hex_digits = "0123456789ABCDEF";
    constexpr unsigned nibble_bits = 4;
    constexpr unsigned nibble_mask = 0x0F;
    std::string quoted = "\"";
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            quoted += '\\';
            quoted += c;
        } else if (is_ascii_control(c)) {
            quoted += R"(\u00)";
            quoted += hex_digits.at(byte >> nibble_bits);
            quoted += hex_digits.at(byte & nibble_mask);
        } else {
            quoted += c;
        }
    }
    return quoted + "\"";
}

std::string single_line_array(const std::vector<std::string>& members) {
    std::string array = "[";
    for (std::size_t i = 0; i < members.size(); ++i) {
        if (i > 0) {
            array += ", ";
        }
        array += toml_string(members.at(i));
    }
    return array + "]";
}

std::string multi_line_array(const std::vector<std::string>& members, std::string_view indent,
                             std::string_view line_ending) {
    std::string array = "[";
    array += line_ending;
    for (const std::string& member : members) {
        array += indent;
        array += entry_indent;
        array += toml_string(member);
        array += ',';
        array += line_ending;
    }
    array += indent;
    return array + "]";
}

// Columns as a terminal counts them for UTF-8 text: continuation bytes take none.
std::size_t column_count(std::string_view text) {
    return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) {
        constexpr unsigned continuation_mask = 0xC0;
        constexpr unsigned continuation_bits = 0x80;
        return (static_cast<unsigned char>(c) & continuation_mask) != continuation_bits;
    }));
}

std::string_view leading_whitespace(std::string_view line) {
    const std::size_t end = line.find_first_not_of(" \t");
    return line.substr(0, end == std::string_view::npos ? line.size() : end);
}

} // namespace

std::string replace_members_array(std::string_view text, const std::vector<std::string>& members,
                                  const std::filesystem::path& file) {
    const TomlDocument document = parse_toml(text, file);
    // Checks that the key exists and holds strings, so the edit never replaces another kind of
    // value.
    (void)document.require_string_array("workspace", "members");
    const TomlValue& value = *document.find("workspace", "members");

    const std::size_t line_start = text.rfind('\n', value.value_begin) + 1;
    const std::string_view before_value = text.substr(line_start, value.value_begin - line_start);
    std::string array = single_line_array(members);
    if (column_count(before_value) + column_count(array) > max_line_columns) {
        const std::string_view line_ending =
            text.find("\r\n") == std::string_view::npos ? "\n" : "\r\n";
        array = multi_line_array(members, leading_whitespace(before_value), line_ending);
    }

    std::string edited(text.substr(0, value.value_begin));
    edited += array;
    edited += text.substr(value.value_end);
    return edited;
}

} // namespace brace
