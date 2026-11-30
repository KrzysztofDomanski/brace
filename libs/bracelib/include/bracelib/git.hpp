#pragma once

#include "bracelib/context.hpp"

#include <filesystem>
#include <vector>

namespace brace {

// Makes `root` a git repository with one commit holding `files`, the paths brace wrote, relative
// to `root`: `git init -q`, `git -c core.safecrlf=false add -- <files>` (split into several calls
// when the list is long), `git commit -q -m "Initial commit from brace"`. Only brace's own files
// are staged, so a file the user already had in the folder, such as credentials or a private key,
// never ends up in the commit. A workspace is useful without a repository, so a missing git, a
// git that cannot start or a failing step prints a warning and returns instead of failing the
// command.
void init_repository(Context& ctx, const std::filesystem::path& root,
                     const std::vector<std::filesystem::path>& files);

} // namespace brace
