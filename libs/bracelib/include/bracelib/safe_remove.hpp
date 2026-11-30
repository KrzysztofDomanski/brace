#pragma once

#include "bracelib/file_writer.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace brace {

// The folder `brace clean` deletes: <root>/build, or <root>/build/<preset> with a preset. Throws
// UsageError when the preset is not a preset name or, on Windows, is a device name such as `NUL`,
// and Error when <root>/build is a link or a junction, is not a folder, or when the target
// resolves to a place outside <root>/build.
[[nodiscard]] std::filesystem::path clean_target(const Workspace& workspace,
                                                 const std::optional<std::string>& preset);

// Deletes `folder`, which lies inside `workspace`, and everything in it through `files`. Links and
// junctions inside it, and `folder` itself when it is one, are removed as links: never followed,
// so nothing outside is touched. On Windows, a name ending in `.` or a space is refused (Error)
// before anything is deleted, because Windows drops that character and the delete could reach a
// different file; so is a device name such as `NUL`, which Windows opens as the device. Throws
// Error when something cannot be removed. Errors show paths relative to the workspace root.
void remove_tree(FileWriter& files, const Workspace& workspace,
                 const std::filesystem::path& folder);

} // namespace brace
