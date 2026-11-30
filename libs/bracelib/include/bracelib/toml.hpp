#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace brace {

// A value brace never reads (float, date, inline table, array that is not all strings), kept as
// its source text so unknown keys can hold any valid value.
struct RawValue {
    std::string text;

    bool operator==(const RawValue&) const = default;
};

struct TomlValue {
    using Data = std::variant<std::string, std::int64_t, bool, std::vector<std::string>, RawValue>;
    Data data;
    std::size_t first_line = 0; // 1-based line of the key
    std::size_t last_line =
        0; // last line of the value; differs from first_line for multi-line arrays
    // Byte offsets of the value in the parsed text, end exclusive, so an edit can replace the
    // value and keep the key, the comment after it and every other byte.
    std::size_t value_begin = 0;
    std::size_t value_end = 0;
};

// The keys and tables of one brace.toml. Tables are named by their full dotted name
// ("workspace", "a.b"); keys before the first header belong to the table "".
class TomlDocument {
public:
    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }
    [[nodiscard]] bool has_table(std::string_view table) const;
    // Nullptr when the table or the key is absent.
    [[nodiscard]] const TomlValue* find(std::string_view table, std::string_view key) const;

    // The getters throw ManifestError "<file>: missing `name` in [workspace]" when the key is
    // required and absent, and "<file>:<line>: `std` must be an integer" when it has another type.
    [[nodiscard]] std::string require_string(std::string_view table, std::string_view key) const;
    [[nodiscard]] std::int64_t require_integer(std::string_view table, std::string_view key) const;
    [[nodiscard]] std::vector<std::string> require_string_array(std::string_view table,
                                                                std::string_view key) const;
    [[nodiscard]] std::optional<std::string> optional_string(std::string_view table,
                                                             std::string_view key) const;
    [[nodiscard]] std::optional<std::int64_t> optional_integer(std::string_view table,
                                                               std::string_view key) const;

private:
    using Table = std::map<std::string, TomlValue, std::less<>>;
    using Tables = std::map<std::string, Table, std::less<>>;

    TomlDocument(std::filesystem::path file, Tables tables)
        : file_(std::move(file)), tables_(std::move(tables)) {}

    std::filesystem::path file_;
    Tables tables_;

    friend TomlDocument parse_toml(std::string_view text, const std::filesystem::path& file);
};

// Reads the TOML subset brace uses: comments, [table] and [a.b] headers, [[array.of.tables]]
// (their keys are skipped), bare, quoted and dotted keys, basic and literal strings, integers,
// booleans and arrays, which may span lines. Arrays of strings are read as such; any other value
// is kept as RawValue. CRLF line endings and a leading byte order mark are accepted.
// Throws ManifestError "<file>:<line>: <problem>" for malformed input, including multi-line
// strings, duplicate keys or tables, and text that is not UTF-8.
[[nodiscard]] TomlDocument parse_toml(std::string_view text, const std::filesystem::path& file);

// True when a line of `text` is the header `[<table>]`, with optional spaces inside the brackets,
// quotes around the name and a trailing comment. Nothing else is read, so this answers for text
// that parse_toml rejects.
[[nodiscard]] bool declares_table(std::string_view text, std::string_view table) noexcept;

} // namespace brace
