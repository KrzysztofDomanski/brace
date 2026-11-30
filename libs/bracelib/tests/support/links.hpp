#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"

#include <filesystem>
#include <string>
#include <system_error>

namespace brace {

// Windows junctions need no special rights, unlike symbolic links, so the junction tests run on
// every Windows machine. Makes `link` (relative to `folder`) point at `target` with
// `mklink /J`; false where that is not possible. The one place unit tests start a process other
// than in system_process_runner_test.cpp: there is no portable API for junctions.
inline bool make_junction(const std::filesystem::path& folder, const std::string& link,
                          const std::string& target) {
    if (detect_host().os != HostOs::windows) {
        return false;
    }
    const SystemEnvironment env;
    const PathToolFinder tools(env, HostOs::windows);
    SystemProcessRunner runner(tools);
    const Command command{.program = "cmd",
                          .args = {"/d", "/c", "mklink", "/J", link, target},
                          .working_dir = folder,
                          .env = {}};
    try {
        return runner.capture(command).exit_code == 0 &&
               std::filesystem::symlink_status(folder / link).type() !=
                   std::filesystem::file_type::directory &&
               std::filesystem::exists(folder / link);
    } catch (const Error&) {
        return false;
    }
}

// `path` in the `\\?\` form, which Windows uses as given: a name ending in a dot or a space keeps
// it instead of losing it. `path` must be absolute: std::filesystem::absolute would itself drop
// the trailing dot. Only meaningful on Windows.
inline std::filesystem::path verbatim_path(const std::filesystem::path& path) {
    std::filesystem::path result("\\\\?\\");
    result += std::filesystem::path(path).make_preferred();
    return result;
}

// Renames `from` to `name` in the same folder through `\\?\` paths, so `name` may end in a dot
// or a space, which no other Windows API allows. False where that is not possible.
inline bool rename_verbatim(const std::filesystem::path& from, const std::string& name) {
    if (detect_host().os != HostOs::windows) {
        return false;
    }
    std::error_code error;
    std::filesystem::rename(verbatim_path(from), verbatim_path(from.parent_path()) / name, error);
    return !error;
}

// A symbolic link to a folder; false when the system does not let the test create one (Windows
// without Developer Mode).
inline bool make_directory_symlink(const std::filesystem::path& target,
                                   const std::filesystem::path& link) {
    std::error_code error;
    std::filesystem::create_directory_symlink(target, link, error);
    return !error;
}

// A symbolic link to a file; false when the system does not let the test create one.
inline bool make_file_symlink(const std::filesystem::path& target,
                              const std::filesystem::path& link) {
    std::error_code error;
    std::filesystem::create_symlink(target, link, error);
    return !error;
}

} // namespace brace
