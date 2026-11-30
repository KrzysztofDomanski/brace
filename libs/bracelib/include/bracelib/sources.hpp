#pragma once

#include "bracelib/member.hpp"
#include "bracelib/workspace.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// The files `brace fmt` and `brace lint` work on (R14).

inline constexpr std::array<std::string_view, 8> source_extensions{".c", ".cc", ".cpp", ".cxx",
                                                                   ".h", ".hh", ".hpp", ".hxx"};
inline constexpr std::array<std::string_view, 4> source_folders{"src", "include", "tests",
                                                                "examples"};

// Windows starts a process with a command line of at most 32767 characters. Batches stay far
// below that so the program name and options always fit too.
inline constexpr std::size_t max_batch_length = 8000;

// The files with a source extension under src/, include/, tests/ and examples/ of every member,
// or of `only` when it is not null: absolute and sorted. Links and Windows junctions are never
// followed and never listed, since clang-format -i would write through them to files outside the
// workspace; neither is anything inside the workspace's build/ folder, even when a member path
// reaches it through a link. On Windows, names that
// Windows would rewrite (a trailing dot or space, a device name such as `nul`) are left out.
// Throws Error when a folder cannot be listed.
[[nodiscard]] std::vector<std::filesystem::path> member_sources(const Workspace& workspace,
                                                                const Member* only);

// `files` as tool arguments: absolute, with forward slashes. An absolute path starts with `/` or
// a drive letter, so no tool can read a file argument as an option or a response file.
[[nodiscard]] std::vector<std::string>
file_arguments(const std::vector<std::filesystem::path>& files);

// True for the extensions a compiler builds on their own: .c .cc .cpp .cxx.
[[nodiscard]] bool is_translation_unit(const std::filesystem::path& file);

// `args` split, in order, into groups whose lengths joined with one space stay within `limit`.
// An argument longer than `limit` gets a group of its own.
[[nodiscard]] std::vector<std::vector<std::string>>
batch_arguments(const std::vector<std::string>& args, std::size_t limit);

} // namespace brace
