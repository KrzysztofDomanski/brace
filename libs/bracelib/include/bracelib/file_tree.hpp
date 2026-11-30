#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

namespace brace {

// Win32 drops a trailing dot or space from the last name in a path it is given, and opens a
// device for names such as `NUL`; MSVC's std::filesystem hands it such paths on Windows. A walk
// that passed such a name on would reach a different entry than the one it listed.
inline constexpr bool names_rewritten_by_windows =
    std::filesystem::path::preferred_separator == '\\';

[[nodiscard]] bool ends_in_dot_or_space(std::string_view name) noexcept;

// True on Windows for a name ending in `.` or a space, or naming a device such as `nul`. Always
// false elsewhere, where these names are ordinary.
[[nodiscard]] bool is_name_windows_rewrites(std::string_view name);

// The type of `path` itself: symlink_status reports symbolic links and Windows junctions as their
// own types, so only a real folder is `directory` and only a real file is `regular`. A missing
// path is `not_found`. Throws Error for any other failure, naming `path` relative to `root`.
[[nodiscard]] std::filesystem::file_type type_without_following(const std::filesystem::path& path,
                                                                const std::filesystem::path& root);

// The entries of `folder`, in the order the system lists them. Throws Error when it cannot be
// listed, naming `folder` relative to `root`.
[[nodiscard]] std::vector<std::filesystem::path> entries_of(const std::filesystem::path& folder,
                                                            const std::filesystem::path& root);

// True when `path` names something below `folder`, not `folder` itself. Compares the paths as
// given; pass resolved paths (weakly_canonical) where links matter.
[[nodiscard]] bool is_strictly_inside(const std::filesystem::path& path,
                                      const std::filesystem::path& folder);

} // namespace brace
