#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// Replaces the value of `members` in [workspace] with `members`, leaving every other byte as it
// was: the key, the comment after the closing bracket, other keys, comments and line endings.
// Writes one line `members = ["a", "b"]` when that line fits in 100 columns, otherwise one entry
// per line, indented four spaces past the key, each with a trailing comma, using the file's line
// ending (CRLF if the file has any, else LF). Comments inside a multi-line array are not kept.
// `file` names the manifest in errors. Throws ManifestError when the text does not parse or
// [workspace] has no `members` array of strings.
[[nodiscard]] std::string replace_members_array(std::string_view text,
                                                const std::vector<std::string>& members,
                                                const std::filesystem::path& file);

} // namespace brace
