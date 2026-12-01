#include "bracelib/toml.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <charconv>
#include <cstdint>
#include <set>
#include <system_error>

namespace brace {

namespace {

using ParsedTables =
    std::map<std::string, std::map<std::string, TomlValue, std::less<>>, std::less<>>;

// Text quoted from the file is cut to this many bytes, so a huge value cannot flood the message.
constexpr std::size_t max_quoted_length = 40;
// Arrays and inline tables nest by recursion; a hostile file must not exhaust the stack.
constexpr int max_nesting_depth = 32;
constexpr std::string_view byte_order_mark = "\xEF\xBB\xBF";

constexpr int hex_base = 16;
constexpr int decimal_base = 10;
constexpr int octal_base = 8;
constexpr int binary_base = 2;
constexpr std::size_t short_unicode_escape_digits = 4;
constexpr std::size_t long_unicode_escape_digits = 8;
constexpr char32_t max_code_point = 0x10FFFF;
constexpr char32_t first_surrogate = 0xD800;
constexpr char32_t last_surrogate = 0xDFFF;

std::string in_backticks(std::string_view text) {
    return quoted_excerpt(text, max_quoted_length);
}

std::string table_label(std::string_view table) {
    if (table.empty()) {
        return "the top level";
    }
    return "[" + shorten_utf8(table, max_quoted_length) + "]";
}

std::string join_key(const std::vector<std::string>& parts, std::size_t count) {
    std::string joined;
    for (std::size_t i = 0; i < count; ++i) {
        if (i > 0) {
            joined += '.';
        }
        joined += parts.at(i);
    }
    return joined;
}

bool is_bare_key_char(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}

std::string_view trim_spaces(std::string_view text) noexcept {
    constexpr std::string_view spaces = " \t\r";
    const std::size_t first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

bool is_quoted(std::string_view text, std::string_view content) noexcept {
    return text.size() == content.size() + 2 && (text.front() == '"' || text.front() == '\'') &&
           text.back() == text.front() && text.substr(1, content.size()) == content;
}

// `[ table ]`, `["table"]` or `['table'] # comment`, with nothing else on the line.
bool is_header_line(std::string_view line, std::string_view table) noexcept {
    line = trim_spaces(line);
    if (!line.starts_with('[') || line.starts_with("[[")) {
        return false;
    }
    const std::size_t closing = line.find(']');
    if (closing == std::string_view::npos) {
        return false;
    }
    const std::string_view rest = trim_spaces(line.substr(closing + 1));
    if (!rest.empty() && !rest.starts_with('#')) {
        return false;
    }
    const std::string_view name = trim_spaces(line.substr(1, closing - 1));
    return name == table || is_quoted(name, table);
}

// Tabs are allowed in strings and comments; every other control character is not.
bool is_control_char(char c) noexcept {
    return is_ascii_control(c) && c != '\t';
}

int digit_value(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + decimal_base;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + decimal_base;
    }
    return hex_base;
}

void append_utf8(std::string& out, char32_t code_point) {
    constexpr char32_t max_one_byte = 0x7F;
    constexpr char32_t max_two_bytes = 0x7FF;
    constexpr char32_t max_three_bytes = 0xFFFF;
    const auto byte = [](char32_t value) { return static_cast<char>(value); };
    if (code_point <= max_one_byte) {
        out += byte(code_point);
    } else if (code_point <= max_two_bytes) {
        out += byte(0xC0U | (code_point >> 6U));
        out += byte(0x80U | (code_point & 0x3FU));
    } else if (code_point <= max_three_bytes) {
        out += byte(0xE0U | (code_point >> 12U));
        out += byte(0x80U | ((code_point >> 6U) & 0x3FU));
        out += byte(0x80U | (code_point & 0x3FU));
    } else {
        out += byte(0xF0U | (code_point >> 18U));
        out += byte(0x80U | ((code_point >> 12U) & 0x3FU));
        out += byte(0x80U | ((code_point >> 6U) & 0x3FU));
        out += byte(0x80U | (code_point & 0x3FU));
    }
}

// The digits of an integer with TOML's `_` separators removed, or nullopt when a character is
// not a digit in `base` or an underscore is not between two digits.
std::optional<std::string> strip_digit_separators(std::string_view digits, int base) {
    std::string stripped;
    bool previous_was_digit = false;
    for (const char c : digits) {
        if (c == '_') {
            if (!previous_was_digit) {
                return std::nullopt;
            }
            previous_was_digit = false;
            continue;
        }
        if (digit_value(c) >= base) {
            return std::nullopt;
        }
        stripped += c;
        previous_was_digit = true;
    }
    if (!previous_was_digit) {
        return std::nullopt;
    }
    return stripped;
}

struct IntegerSyntax {
    std::string digits; // separators removed, with a leading '-' for negative decimals
    int base = decimal_base;
};

// The base a `0x`, `0o` or `0b` prefix selects, or 0 for any other letter.
int prefix_base(char prefix) noexcept {
    switch (prefix) {
    case 'x':
        return hex_base;
    case 'o':
        return octal_base;
    case 'b':
        return binary_base;
    default:
        return 0;
    }
}

// Recognises TOML integers: decimal with optional sign and no leading zeros, or 0x, 0o, 0b.
std::optional<IntegerSyntax> integer_syntax(std::string_view token) {
    constexpr std::size_t prefix_length = 2;
    if (token.size() > prefix_length && token.front() == '0') {
        const int base = prefix_base(token.at(1));
        if (base == 0) {
            return std::nullopt;
        }
        auto digits = strip_digit_separators(token.substr(prefix_length), base);
        if (!digits) {
            return std::nullopt;
        }
        return IntegerSyntax{.digits = std::move(*digits), .base = base};
    }
    std::string sign;
    if (!token.empty() && (token.front() == '+' || token.front() == '-')) {
        if (token.front() == '-') {
            sign = "-";
        }
        token.remove_prefix(1);
    }
    if (token.size() > 1 && token.front() == '0') {
        return std::nullopt;
    }
    auto digits = strip_digit_separators(token, decimal_base);
    if (!digits) {
        return std::nullopt;
    }
    return IntegerSyntax{.digits = sign + *digits, .base = decimal_base};
}

bool starts_like_number(std::string_view token) noexcept {
    const char first = token.front();
    return (first >= '0' && first <= '9') || first == '+' || first == '-' ||
           token.starts_with("inf") || token.starts_with("nan");
}

class Parser {
public:
    Parser(std::string_view text, std::filesystem::path file)
        : text_(text), file_(std::move(file)) {}

    ParsedTables parse() {
        check_utf8();
        if (text_.starts_with(byte_order_mark)) {
            pos_ = byte_order_mark.size();
        }
        while (true) {
            skip_spaces();
            if (at_end()) {
                break;
            }
            if (peek() == '[') {
                parse_header();
                expect_line_end("the table header");
            } else if (peek() != '#' && !at_newline()) {
                parse_key_value();
                expect_line_end("the value");
            }
            skip_comment();
            if (at_newline()) {
                skip_newline();
            }
        }
        return std::move(tables_);
    }

private:
    [[nodiscard]] bool at_end() const noexcept { return pos_ >= text_.size(); }

    [[nodiscard]] char peek(std::size_t ahead = 0) const noexcept {
        return pos_ + ahead < text_.size() ? text_.at(pos_ + ahead) : '\0';
    }

    [[nodiscard]] bool at_newline() const noexcept {
        return peek() == '\n' || (peek() == '\r' && peek(1) == '\n');
    }

    [[nodiscard]] bool at_line_end() const noexcept { return at_end() || at_newline(); }

    void skip_newline() noexcept {
        pos_ += peek() == '\r' ? std::size_t{2} : std::size_t{1};
        ++line_;
    }

    void skip_spaces() noexcept {
        while (peek() == ' ' || peek() == '\t') {
            ++pos_;
        }
    }

    void skip_comment() noexcept {
        if (peek() != '#') {
            return;
        }
        while (!at_line_end()) {
            ++pos_;
        }
    }

    // Spaces, comments and line breaks, as allowed between the elements of an array.
    void skip_blank_space() noexcept {
        while (true) {
            skip_spaces();
            skip_comment();
            if (!at_newline()) {
                return;
            }
            skip_newline();
        }
    }

    [[noreturn]] void fail(std::string_view message) const { fail_at(line_, message); }

    [[noreturn]] void fail_at(std::size_t line, std::string_view message) const {
        throw ManifestError({.file = file_, .line = line}, message);
    }

    // What the parser found instead of what it expected, for error messages.
    [[nodiscard]] std::string next_text() const {
        if (at_end()) {
            return "the end of the file";
        }
        if (at_newline()) {
            return "the end of the line";
        }
        if (peek() == '\r') {
            return "a carriage return without a line feed";
        }
        std::size_t end = pos_;
        while (end < text_.size() && text_.at(end) != '\n' && text_.at(end) != '\r') {
            ++end;
        }
        return in_backticks(text_.substr(pos_, end - pos_));
    }

    void check_utf8() const {
        std::size_t line = 1;
        std::size_t line_start = 0;
        while (line_start <= text_.size()) {
            std::size_t line_end = text_.find('\n', line_start);
            if (line_end == std::string_view::npos) {
                line_end = text_.size();
            }
            if (!is_valid_utf8(text_.substr(line_start, line_end - line_start))) {
                fail_at(line, "the file is not valid UTF-8; save it with UTF-8 encoding");
            }
            line_start = line_end + 1;
            ++line;
        }
    }

    void expect_line_end(std::string_view after) {
        skip_spaces();
        if (peek() == '#' || at_line_end()) {
            return;
        }
        fail("expected the end of the line after " + std::string(after) + ", found " + next_text() +
             "; put each key and table header on its own line");
    }

    void parse_header() {
        ++pos_;
        const bool is_array_of_tables = peek() == '[';
        if (is_array_of_tables) {
            ++pos_;
        }
        const std::vector<std::string> path = parse_key_path();
        const std::string_view closing = is_array_of_tables ? "]]" : "]";
        if (!text_.substr(pos_).starts_with(closing)) {
            fail("expected `" + std::string(closing) + "` to close the table header, found " +
                 next_text());
        }
        pos_ += closing.size();
        in_array_of_tables_ = is_array_of_tables;
        if (is_array_of_tables) {
            return;
        }
        current_table_ = join_key(path, path.size());
        if (!declared_tables_.insert(current_table_).second) {
            fail(table_label(current_table_) + " appears twice; merge the two tables into one");
        }
        tables_[current_table_];
    }

    // Dotted keys: `a.b.c`, with optional spaces around the dots. Leaves the cursor after the
    // spaces that follow the last part.
    std::vector<std::string> parse_key_path() {
        std::vector<std::string> parts;
        while (true) {
            skip_spaces();
            parts.push_back(parse_key_part());
            skip_spaces();
            if (peek() != '.') {
                return parts;
            }
            ++pos_;
        }
    }

    std::string parse_key_part() {
        if (peek() == '"') {
            return parse_basic_string();
        }
        if (peek() == '\'') {
            return parse_literal_string();
        }
        const std::size_t start = pos_;
        while (is_bare_key_char(peek())) {
            ++pos_;
        }
        if (pos_ == start) {
            fail("expected a key, found " + next_text() +
                 "; keys use letters, digits, `_` and `-`, or quotes");
        }
        return std::string(text_.substr(start, pos_ - start));
    }

    void parse_key_value() {
        const std::size_t first_line = line_;
        const std::vector<std::string> path = parse_key_path();
        const std::string& key = path.back();
        if (peek() != '=') {
            fail("expected `=` after the key " + in_backticks(join_key(path, path.size())) +
                 ", found " + next_text());
        }
        ++pos_;
        skip_spaces();
        TomlValue value;
        value.first_line = first_line;
        value.value_begin = pos_;
        value.data = parse_value(0);
        value.value_end = pos_;
        value.last_line = line_;
        if (in_array_of_tables_) {
            return;
        }
        std::string table = current_table_;
        if (path.size() > 1) {
            table += (table.empty() ? "" : ".") + join_key(path, path.size() - 1);
        }
        if (!tables_[table].emplace(key, std::move(value)).second) {
            fail_at(first_line, in_backticks(key) + " appears twice in " + table_label(table) +
                                    "; keep one of them");
        }
    }

    TomlValue::Data parse_value(int depth) {
        if (depth > max_nesting_depth) {
            fail("arrays and inline tables are nested too deeply");
        }
        switch (peek()) {
        case '"':
            return parse_basic_string();
        case '\'':
            return parse_literal_string();
        case '[':
            return parse_array(depth);
        case '{':
            return parse_inline_table(depth);
        default:
            return parse_scalar();
        }
    }

    std::string parse_basic_string() {
        if (text_.substr(pos_).starts_with(R"(""")")) {
            fail("multi-line strings are not supported; write the string on one line");
        }
        ++pos_;
        std::string value;
        while (true) {
            if (at_line_end()) {
                fail(R"(unterminated string; close it with `"` on the same line)");
            }
            const char c = peek();
            if (c == '"') {
                ++pos_;
                return value;
            }
            if (c == '\\') {
                parse_escape(value);
            } else if (is_control_char(c)) {
                fail(
                    R"(a string contains a control character; write it as an escape such as `\t`)");
            } else {
                value += c;
                ++pos_;
            }
        }
    }

    void parse_escape(std::string& value) {
        ++pos_;
        const char escape = peek();
        if (at_line_end()) {
            fail(R"(unterminated string; close it with `"` on the same line)");
        }
        ++pos_;
        switch (escape) {
        case 'b':
            value += '\b';
            return;
        case 't':
            value += '\t';
            return;
        case 'n':
            value += '\n';
            return;
        case 'f':
            value += '\f';
            return;
        case 'r':
            value += '\r';
            return;
        case '"':
        case '\\':
            value += escape;
            return;
        case 'u':
            append_utf8(value, parse_unicode_escape(short_unicode_escape_digits));
            return;
        case 'U':
            append_utf8(value, parse_unicode_escape(long_unicode_escape_digits));
            return;
        default:
            --pos_;
            fail("unknown escape `\\" + std::string(text_.substr(pos_, 1)) +
                 R"(` in a string; use `\\` for a backslash)");
        }
    }

    char32_t parse_unicode_escape(std::size_t digit_count) {
        const std::string escape =
            digit_count == short_unicode_escape_digits ? R"(`\u`)" : R"(`\U`)";
        char32_t code_point = 0;
        for (std::size_t i = 0; i < digit_count; ++i) {
            const int digit = digit_value(peek());
            if (digit >= hex_base) {
                fail("a " + escape + " escape needs " + std::to_string(digit_count) +
                     " hex digits");
            }
            code_point = (code_point * hex_base) + static_cast<char32_t>(digit);
            ++pos_;
        }
        const bool is_surrogate = code_point >= first_surrogate && code_point <= last_surrogate;
        if (code_point > max_code_point || is_surrogate) {
            fail("a " + escape + " escape names a value that is not a Unicode character");
        }
        return code_point;
    }

    std::string parse_literal_string() {
        if (text_.substr(pos_).starts_with("'''")) {
            fail("multi-line strings are not supported; write the string on one line");
        }
        ++pos_;
        const std::size_t start = pos_;
        while (peek() != '\'') {
            if (at_line_end()) {
                fail("unterminated string; close it with `'` on the same line");
            }
            if (is_control_char(peek())) {
                fail("a string contains a control character; use a \"...\" string with an "
                     "escape such as `\\t`");
            }
            ++pos_;
        }
        ++pos_;
        return std::string(text_.substr(start, pos_ - 1 - start));
    }

    // An array of strings becomes std::vector<std::string>; any other array is kept as RawValue.
    TomlValue::Data parse_array(int depth) {
        const std::size_t start = pos_;
        const std::size_t start_line = line_;
        ++pos_;
        std::vector<std::string> strings;
        bool only_strings = true;
        while (true) {
            skip_blank_space();
            if (peek() == ']') {
                break;
            }
            if (at_end()) {
                fail_at(start_line, "unterminated array; close it with `]`");
            }
            TomlValue::Data element = parse_value(depth + 1);
            if (auto* text = std::get_if<std::string>(&element)) {
                strings.push_back(std::move(*text));
            } else {
                only_strings = false;
            }
            skip_blank_space();
            if (peek() == ',') {
                ++pos_;
            } else if (peek() != ']') {
                if (at_end()) {
                    fail_at(start_line, "unterminated array; close it with `]`");
                }
                fail("expected `,` or `]` in the array, found " + next_text());
            }
        }
        ++pos_;
        if (only_strings) {
            return strings;
        }
        return RawValue{.text = std::string(text_.substr(start, pos_ - start))};
    }

    // Inline tables are only checked for syntax; brace reads no key inside one.
    TomlValue::Data parse_inline_table(int depth) {
        const std::size_t start = pos_;
        ++pos_;
        skip_spaces();
        if (peek() != '}') {
            while (true) {
                const std::vector<std::string> path = parse_key_path();
                if (peek() != '=') {
                    fail("expected `=` after the key " + in_backticks(join_key(path, path.size())) +
                         ", found " + next_text());
                }
                ++pos_;
                skip_spaces();
                (void)parse_value(depth + 1);
                skip_spaces();
                if (peek() == '}') {
                    break;
                }
                if (peek() != ',') {
                    fail("expected `,` or `}` in the inline table, found " + next_text() +
                         "; inline tables must fit on one line");
                }
                ++pos_;
            }
        }
        ++pos_;
        return RawValue{.text = std::string(text_.substr(start, pos_ - start))};
    }

    // Booleans, integers, and values brace keeps as RawValue: floats, dates and times.
    TomlValue::Data parse_scalar() {
        const std::size_t start = pos_;
        while (!at_line_end() && peek() != '\r' && peek() != '#' && peek() != ',' &&
               peek() != ']' && peek() != '}') {
            ++pos_;
        }
        std::string_view token = text_.substr(start, pos_ - start);
        while (!token.empty() && (token.back() == ' ' || token.back() == '\t')) {
            token.remove_suffix(1);
        }
        pos_ = start + token.size();
        if (token.empty()) {
            fail("expected a value, found " + next_text());
        }
        if (token == "true" || token == "false") {
            return token == "true";
        }
        if (auto syntax = integer_syntax(token)) {
            return to_integer(*syntax, token);
        }
        if (!starts_like_number(token)) {
            fail("invalid value " + in_backticks(token) + R"(; put text in double quotes ("..."))");
        }
        return RawValue{.text = std::string(token)};
    }

    [[nodiscard]] std::int64_t to_integer(const IntegerSyntax& syntax,
                                          std::string_view token) const {
        std::int64_t value = 0;
        const char* const first = syntax.digits.data();
        const char* const last = first + syntax.digits.size();
        const auto [end, error] = std::from_chars(first, last, value, syntax.base);
        if (error == std::errc::result_out_of_range) {
            fail("integer " + in_backticks(token) + " does not fit in 64 bits");
        }
        if (error != std::errc{} || end != last) {
            fail("invalid integer " + in_backticks(token));
        }
        return value;
    }

    std::string_view text_;
    std::filesystem::path file_;
    std::size_t pos_ = 0;
    std::size_t line_ = 1;
    std::string current_table_;
    bool in_array_of_tables_ = false;
    std::set<std::string, std::less<>> declared_tables_;
    ParsedTables tables_;
};

const TomlValue& require_value(const TomlDocument& document, std::string_view table,
                               std::string_view key) {
    const TomlValue* value = document.find(table, key);
    if (value == nullptr) {
        throw ManifestError({.file = document.file()},
                            "missing " + in_backticks(key) + " in " + table_label(table));
    }
    return *value;
}

template <typename T>
const T& expect_type(const TomlDocument& document, const TomlValue& value, std::string_view key,
                     std::string_view type_name) {
    const T* typed = std::get_if<T>(&value.data);
    if (typed == nullptr) {
        throw ManifestError({.file = document.file(), .line = value.first_line},
                            in_backticks(key) + " must be " + std::string(type_name));
    }
    return *typed;
}

constexpr std::string_view a_string = "a string";
constexpr std::string_view an_integer = "an integer";

} // namespace

bool TomlDocument::has_table(std::string_view table) const {
    return tables_.contains(table);
}

const TomlValue* TomlDocument::find(std::string_view table, std::string_view key) const {
    const auto table_entry = tables_.find(table);
    if (table_entry == tables_.end()) {
        return nullptr;
    }
    const auto value_entry = table_entry->second.find(key);
    if (value_entry == table_entry->second.end()) {
        return nullptr;
    }
    return &value_entry->second;
}

std::string TomlDocument::require_string(std::string_view table, std::string_view key) const {
    return expect_type<std::string>(*this, require_value(*this, table, key), key, a_string);
}

std::int64_t TomlDocument::require_integer(std::string_view table, std::string_view key) const {
    return expect_type<std::int64_t>(*this, require_value(*this, table, key), key, an_integer);
}

std::vector<std::string> TomlDocument::require_string_array(std::string_view table,
                                                            std::string_view key) const {
    return expect_type<std::vector<std::string>>(*this, require_value(*this, table, key), key,
                                                 "an array of strings");
}

std::optional<std::string> TomlDocument::optional_string(std::string_view table,
                                                         std::string_view key) const {
    const TomlValue* value = find(table, key);
    if (value == nullptr) {
        return std::nullopt;
    }
    return expect_type<std::string>(*this, *value, key, a_string);
}

std::optional<std::int64_t> TomlDocument::optional_integer(std::string_view table,
                                                           std::string_view key) const {
    const TomlValue* value = find(table, key);
    if (value == nullptr) {
        return std::nullopt;
    }
    return expect_type<std::int64_t>(*this, *value, key, an_integer);
}

TomlDocument parse_toml(std::string_view text, const std::filesystem::path& file) {
    return {file, Parser(text, file).parse()};
}

bool declares_table(std::string_view text, std::string_view table) noexcept {
    if (text.starts_with(byte_order_mark)) {
        text.remove_prefix(byte_order_mark.size());
    }
    while (!text.empty()) {
        const std::size_t newline = text.find('\n');
        if (is_header_line(text.substr(0, newline), table)) {
            return true;
        }
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
    }
    return false;
}

} // namespace brace
