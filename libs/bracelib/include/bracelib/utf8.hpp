#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// Text helpers: UTF-8 checks, path conversions, terminal escaping and short quotes for messages.

// Paths: on Windows std::filesystem::path(std::string)
// reads the string in the ANSI code page, which breaks non-ASCII names; these go through
// char8_t so every platform treats the bytes as UTF-8.

// True when `text` is well-formed UTF-8: no overlong forms, surrogates or values above U+10FFFF.
[[nodiscard]] bool is_valid_utf8(std::string_view text);

// Throws Error when `text` is not valid UTF-8 or contains a NUL. Callers handling a value the
// user typed rethrow it as UsageError.
[[nodiscard]] std::filesystem::path path_from_utf8(std::string_view text);

// Throws Error when the path cannot be expressed in UTF-8 (on Windows, a name with an unpaired
// UTF-16 surrogate).
[[nodiscard]] std::string utf8_from_path(const std::filesystem::path& path);

// Like utf8_from_path, with forward slashes as separators, for messages and generated files.
[[nodiscard]] std::string generic_utf8_from_path(const std::filesystem::path& path);

// The text with everything a terminal could act on made visible: C0 controls and DEL as `\n`,
// `\r`, `\t` or `\xNN`, C1 controls as the `\xNN` escapes of their two bytes, and bytes that are
// not valid UTF-8 as `\xNN`. Text from brace.toml or the file system can then not move the
// cursor, start an escape sequence or fake a line of brace output.
[[nodiscard]] std::string escape_for_terminal(std::string_view text);

// True for the C0 control characters (below U+0020, tab included) and DEL.
[[nodiscard]] bool is_ascii_control(char c) noexcept;

// A to Z become a to z; every other byte, including those of multi-byte characters, is kept.
[[nodiscard]] char to_lower_ascii(char c) noexcept;
[[nodiscard]] std::string lower_ascii(std::string_view text);

// `text` cut to at most `max_bytes` bytes followed by "...", or `text` itself when it fits. The
// cut never falls inside a multi-byte character, so the result stays valid UTF-8.
[[nodiscard]] std::string shorten_utf8(std::string_view text, std::size_t max_bytes);

// shorten_utf8 in backticks, for quoting file contents or user input in an error message
// without letting a huge value flood the line.
[[nodiscard]] std::string quoted_excerpt(std::string_view text, std::size_t max_bytes);

// The items joined with ", " for a message, such as "core, server".
[[nodiscard]] std::string comma_separated(const std::vector<std::string>& items);

} // namespace brace
