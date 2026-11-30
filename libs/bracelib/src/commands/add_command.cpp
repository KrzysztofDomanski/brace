#include "bracelib/cmake_edit.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/names.hpp"
#include "bracelib/toml_edit.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"
#include "command_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::size_t max_quoted_length = 64;
// `brace clean` deletes this folder, so no member may live in it.
constexpr std::string_view build_folder = "build";
// The workspace's CMake helpers; `brace init` refuses a folder whose copy differs.
constexpr std::string_view cmake_helpers_folder = "cmake";
constexpr std::string_view root_cmake_lists = "CMakeLists.txt";

std::string in_backticks(std::string_view text) {
    return quoted_excerpt(text, max_quoted_length);
}

std::string described(const Member& member) {
    return "`" + member.name + "` (" + generic_utf8_from_path(member.path) + ")";
}

bool contains_ignoring_case(const std::vector<std::string>& names, std::string_view name) {
    const std::string lowered = lower_ascii(name);
    return std::ranges::any_of(
        names, [&lowered](const std::string& other) { return lower_ascii(other) == lowered; });
}

// Targets are compared without regard to case because Windows and macOS file systems ignore it
// (design D3).
void refuse_taken_name(const Workspace& workspace, const Member& candidate) {
    const std::vector<std::string> new_targets = member_targets(candidate);
    for (const Member& existing : workspace.members) {
        if (lower_ascii(existing.name) == lower_ascii(candidate.name)) {
            throw Error("the workspace already has a member named " + described(existing) +
                        "; choose another name");
        }
        for (const std::string& target : member_targets(existing)) {
            if (contains_ignoring_case(new_targets, target)) {
                throw Error("a member named `" + candidate.name + "` would add the CMake target `" +
                            target + "`, which member " + described(existing) +
                            " already has; choose another name");
            }
        }
    }
}

// The deps in the order given, each once. Each must be a library member (R7).
std::vector<std::string> checked_deps(const Workspace& workspace,
                                      const std::vector<std::string>& deps) {
    std::vector<std::string> checked;
    for (const std::string& dep : deps) {
        const auto member = std::ranges::find(workspace.members, dep, &Member::name);
        if (member == workspace.members.end()) {
            throw Error("--dep " + in_backticks(dep) +
                        " is not a member of this workspace; add the library first with "
                        "`brace add " +
                        shorten_utf8(dep, max_quoted_length) + " --static`");
        }
        if (!is_library(member->kind)) {
            throw Error("--dep " + described(*member) +
                        " is an app; only library members can be linked");
        }
        if (std::ranges::find(checked, dep) == checked.end()) {
            checked.push_back(dep);
        }
    }
    return checked;
}

// The member folder relative to the root. --path is taken relative to the current folder.
std::filesystem::path requested_path(const Context& ctx, const Workspace& workspace,
                                     const AddRequest& request) {
    if (!request.path) {
        return default_member_path(request.name, request.kind);
    }
    const std::filesystem::path relative =
        absolute_from_cwd(ctx, *request.path).lexically_relative(workspace.root);
    if (relative.empty() || relative == "." || *relative.begin() == "..") {
        throw Error("--path " + in_backticks(generic_utf8_from_path(*request.path)) +
                    " is not inside the workspace at `" + generic_utf8_from_path(workspace.root) +
                    "`; choose a folder inside it, such as " +
                    generic_utf8_from_path(default_member_path(request.name, request.kind)));
    }
    return relative;
}

void refuse_overlapping_member(const Workspace& workspace, const std::string& path) {
    const std::string lowered = lower_ascii(path);
    for (const Member& existing : workspace.members) {
        const std::string other = lower_ascii(generic_utf8_from_path(existing.path));
        if (lowered == other || lowered.starts_with(other + "/") ||
            other.starts_with(lowered + "/")) {
            throw Error("member path " + in_backticks(path) + " overlaps member " +
                        described(existing) + "; choose a folder outside every member");
        }
    }
}

// The rules the members array follows (relative, inside the root once links are followed), plus:
// a path CMake can take unquoted, nothing under build/ or cmake/, and no folder inside or around
// another member. `.git` and `.github` cannot get through, since CMake paths have no `.`. A link
// inside the workspace that leads into build/ or a member is refused when the files are written,
// because FileTransaction writes only into plain folders.
std::filesystem::path checked_member_path(const Workspace& workspace,
                                          const std::filesystem::path& relative) {
    if (const std::optional<std::string> problem =
            member_path_problem(workspace.root, generic_utf8_from_path(relative))) {
        throw Error(*problem);
    }
    const std::string path = cmake_member_path(relative);
    const std::string top = lower_ascii(generic_utf8_from_path(*relative.begin()));
    if (top == build_folder) {
        throw Error("member path " + in_backticks(path) +
                    " is inside build/, which `brace clean` deletes; choose another folder");
    }
    if (top == cmake_helpers_folder) {
        throw Error("member path " + in_backticks(path) +
                    " is inside cmake/, which holds the workspace's CMake helpers; choose another "
                    "folder");
    }
    refuse_overlapping_member(workspace, path);
    return path_from_utf8(path);
}

std::vector<std::string> member_paths(const Workspace& workspace) {
    std::vector<std::string> paths;
    paths.reserve(workspace.members.size() + 1);
    for (const Member& member : workspace.members) {
        paths.push_back(generic_utf8_from_path(member.path));
    }
    return paths;
}

std::vector<std::string> library_paths(const Workspace& workspace) {
    std::vector<std::string> paths;
    for (const Member& member : workspace.members) {
        if (is_library(member.kind)) {
            paths.push_back(generic_utf8_from_path(member.path));
        }
    }
    return paths;
}

// Both root edits are computed before anything is written, so a missing marker line or a broken
// brace.toml stops the command with the disk untouched.
void plan_root_edits(FileTransaction& transaction, const Workspace& workspace,
                     const Member& member) {
    const std::string path = generic_utf8_from_path(member.path);
    const std::filesystem::path manifest_path(manifest_file_name);
    const std::string manifest = read_root_file(workspace.root, manifest_file_name);
    std::vector<std::string> members = member_paths(workspace);
    members.push_back(path);
    std::string updated_manifest = replace_members_array(manifest, members, manifest_path);

    const std::string cmake = read_root_file(workspace.root, root_cmake_lists);
    std::string updated_cmake = add_member_to_block(
        cmake, {.path = path, .is_library = is_library(member.kind)}, library_paths(workspace));

    transaction.add_replacement(manifest_path, manifest, std::move(updated_manifest));
    transaction.add_replacement(std::filesystem::path(root_cmake_lists), cmake,
                                std::move(updated_cmake));
}

Member planned_member(const Context& ctx, const Workspace& workspace, const AddRequest& request) {
    validate_name(request.name, "member name");
    Member member{.name = request.name, .kind = request.kind, .path = {}, .deps = {}};
    refuse_taken_name(workspace, member);
    member.deps = checked_deps(workspace, request.deps);
    member.path = checked_member_path(workspace, requested_path(ctx, workspace, request));
    return member;
}

} // namespace

int run_add(Context& ctx, const AddRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const Member member = planned_member(ctx, workspace, request);
    FileTransaction transaction(ctx.files(), workspace.root);
    for (GeneratedFile& file : generate_member(workspace.name, member)) {
        transaction.add_new_file(file.relative_path, std::move(file.content));
    }
    plan_root_edits(transaction, workspace, member);

    write_or_show_plan(ctx, transaction, workspace.root);
    if (!ctx.dry_run()) {
        ctx.console().status("Added", std::string(kind_display_name(member.kind)) + " `" +
                                          member.name + "` at " +
                                          generic_utf8_from_path(member.path));
    }
    return 0;
}

} // namespace brace
