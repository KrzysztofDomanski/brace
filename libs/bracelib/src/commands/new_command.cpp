#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/git.hpp"
#include "bracelib/names.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"
#include "command_steps.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace brace {

namespace {

// Folders of a workspace that hold its members or its build output. A new workspace in one of
// them would be taken for a member, or deleted by `brace clean`.
constexpr std::array<std::string_view, 3> member_and_build_folders{"apps", "libs",
                                                                   build_folder_name};

std::filesystem::path target_folder(const Context& ctx, const NewRequest& request) {
    return absolute_from_cwd(ctx, request.path ? *request.path : path_from_utf8(request.name));
}

// The folder may be missing or empty; anything else there belongs to the user (R2).
void refuse_used_folder(const Context& ctx, const std::filesystem::path& folder) {
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::symlink_status(folder, error).type();
    if (type == std::filesystem::file_type::not_found) {
        return;
    }
    if (type != std::filesystem::file_type::directory) {
        throw Error("`" + shown_path(ctx, folder) +
                    "` already exists and is not a folder; choose another name or pass --path");
    }
    if (!is_empty_folder(folder)) {
        throw Error(described_folder(ctx, folder) +
                    " already exists and is not empty; choose another name or pass --path");
    }
}

// A workspace may sit next to the members of another one, but not inside its apps/, libs/ or
// build/ folder.
void refuse_member_or_build_folder(const Context& ctx, const std::filesystem::path& folder) {
    const std::optional<std::filesystem::path> root = enclosing_workspace_root(folder);
    if (!root) {
        return;
    }
    const std::filesystem::path relative = folder.lexically_relative(*root);
    if (relative.empty()) {
        return;
    }
    const std::string top = lower_ascii(generic_utf8_from_path(*relative.begin()));
    if (std::ranges::find(member_and_build_folders, top) != member_and_build_folders.end()) {
        throw Error(described_folder(ctx, folder) + " is inside " + top +
                    "/ of the workspace at `" + generic_utf8_from_path(*root) +
                    "`; choose a folder outside its apps/, libs/ and build/, or add a member "
                    "with `brace add <name>` in that workspace");
    }
}

FileTransaction plan_workspace(Context& ctx, const NewRequest& request,
                               const std::filesystem::path& folder, const Member& member) {
    FileSet files = generate_workspace(
        {.name = request.name, .cxx_std = request.cxx_std, .with_ci = request.ci}, member);
    FileTransaction transaction(ctx.files(), folder);
    for (GeneratedFile& file : files) {
        transaction.add_new_file(file.relative_path, std::move(file.content));
    }
    return transaction;
}

} // namespace

int run_new(Context& ctx, const NewRequest& request) {
    validate_name(request.name, "workspace name");
    const std::filesystem::path folder = target_folder(ctx, request);
    refuse_used_folder(ctx, folder);
    refuse_member_or_build_folder(ctx, folder);
    const Member member = first_member(request.name, request.kind);
    FileTransaction transaction = plan_workspace(ctx, request, folder, member);

    write_or_show_plan(ctx, transaction, folder);
    if (request.vcs == Vcs::git) {
        init_repository(ctx, folder, transaction.new_file_paths());
    }
    if (!ctx.dry_run()) {
        report_created_workspace(ctx, member, request.name, shown_path(ctx, folder));
    }
    return 0;
}

} // namespace brace
