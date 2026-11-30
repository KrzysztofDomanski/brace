#pragma once

#include "bracelib/file_writer.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

// True when `path` names something below `folder`, not `folder` itself. Compares the paths as
// given; resolve links first where they matter.
[[nodiscard]] bool is_strictly_inside(const std::filesystem::path& path,
                                      const std::filesystem::path& folder);

// The folder `brace clean` deletes: <root>/build, or <root>/build/<preset> with a preset. Throws
// UsageError when the preset is not a preset name or, on Windows, is a device name such as `NUL`,
// and Error when <root>/build is a link or a junction, is not a folder, or when the target
// resolves to a place outside <root>/build.
[[nodiscard]] std::filesystem::path clean_target(const Workspace& workspace,
                                                 const std::optional<std::string>& preset);

// <root>/build/<preset>/<below> (<root>/build/<preset> when `below` is empty) for a command that
// writes or deletes there. Throws Error when <root>/build, <root>/build/<preset> or a folder of
// `below` exists but is a link, a junction or a file, so such a command cannot be led outside
// the build folder. `preset` and `below` come from brace itself, not from the user.
[[nodiscard]] std::filesystem::path real_build_folder(const Workspace& workspace,
                                                      std::string_view preset,
                                                      const std::filesystem::path& below);

// Deletes the files with `extension` (such as ".gcda") anywhere below `folder`, through `files`.
// Links are never followed, and a link with that extension is removed as a link. On Windows, names
// Windows would rewrite are refused as in remove_tree.
void remove_files_with_extension(FileWriter& files, const Workspace& workspace,
                                 const std::filesystem::path& folder, std::string_view extension);

// Deletes `folder`, which lies inside `workspace`, and everything in it through `files`. Links and
// junctions inside it, and `folder` itself when it is one, are removed as links: never followed,
// so nothing outside is touched. On Windows, a name ending in `.` or a space is refused (Error)
// before anything is deleted, because Windows drops that character and the delete could reach a
// different file; so is a device name such as `NUL`, which Windows opens as the device. Throws
// Error when something cannot be removed. Errors show paths relative to the workspace root.
void remove_tree(FileWriter& files, const Workspace& workspace,
                 const std::filesystem::path& folder);

} // namespace brace
