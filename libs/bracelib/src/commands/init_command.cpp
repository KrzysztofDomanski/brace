#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/git.hpp"
#include "bracelib/names.hpp"
#include "bracelib/utf8.hpp"
#include "command_steps.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

// Any of these means the folder already is, or is meant to be, a CMake project (R3).
constexpr std::array project_entries{"CMakeLists.txt", "CMakePresets.json", "brace.toml", "apps",
                                     "libs"};
// Generated files under this folder are needed by the build, so an existing file there is not
// kept the way an existing README.md or .gitignore is.
constexpr std::string_view cmake_helpers_folder = "cmake";
constexpr std::size_t max_quoted_length = 64;

void require_folder(const Context& ctx, const std::filesystem::path& folder) {
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error)) {
        throw Error(described_folder(ctx, folder) +
                    " does not exist; create it first, or use `brace new`");
    }
}

// A workspace inside another one would be taken for part of it: its folders for members, its
// brace.toml for a member manifest.
void refuse_folder_inside_workspace(const Context& ctx, const std::filesystem::path& folder) {
    if (const std::optional<std::filesystem::path> root = enclosing_workspace_root(folder)) {
        throw Error(described_folder(ctx, folder) + " is inside the workspace at `" +
                    generic_utf8_from_path(*root) +
                    "`; add a member with `brace add <name>` there, or choose a folder outside it");
    }
}

// --name, or the folder's name. A folder name that is not a valid workspace name gets a hint
// to pass --name; the UsageError is thrown after the handler ends (see the ASan note in the
// conventions).
std::string workspace_name(const std::filesystem::path& folder, const InitRequest& request) {
    if (request.name) {
        validate_name(*request.name, "workspace name");
        return *request.name;
    }
    const std::string name = utf8_from_path(folder.filename());
    bool valid = true;
    try {
        validate_name(name, "workspace name");
    } catch (const UsageError&) {
        valid = false;
    }
    if (!valid) {
        throw UsageError("the folder name " + quoted_excerpt(name, max_quoted_length) +
                         " is not a valid workspace name; pass --name with a name that starts "
                         "with a letter and uses only letters, digits, `_` and `-`");
    }
    return name;
}

void refuse_existing_project(const Context& ctx, const std::filesystem::path& folder) {
    for (const std::string_view entry : project_entries) {
        if (entry_exists(folder / entry)) {
            throw Error(shown_path(ctx, folder / entry) +
                        " already exists; `brace init` needs a folder with no CMakeLists.txt, "
                        "CMakePresets.json, brace.toml, apps/ or libs/, so use `brace new "
                        "<name>` to start in a new folder");
        }
    }
}

bool is_cmake_helper(const std::filesystem::path& relative) {
    return !relative.empty() && *relative.begin() == cmake_helpers_folder;
}

struct InitPlan {
    FileTransaction transaction;
    std::vector<std::filesystem::path> kept; // generated files the folder already has
};

InitPlan plan_init(Context& ctx, const std::filesystem::path& folder, FileSet files) {
    InitPlan plan{.transaction = FileTransaction(ctx.files(), folder), .kept = {}};
    for (GeneratedFile& file : files) {
        if (!entry_exists(folder / file.relative_path)) {
            plan.transaction.add_new_file(file.relative_path, std::move(file.content));
        } else if (is_cmake_helper(file.relative_path)) {
            throw Error(shown_path(ctx, folder / file.relative_path) +
                        " already exists and `brace init` writes its own CMake helpers to "
                        "cmake/; move it away first");
        } else {
            plan.kept.push_back(file.relative_path);
        }
    }
    return plan;
}

void report_kept_files(Context& ctx, const std::filesystem::path& folder,
                       const std::vector<std::filesystem::path>& kept) {
    for (const std::filesystem::path& path : kept) {
        const std::string shown = shown_path(ctx, folder / path);
        if (ctx.dry_run()) {
            ctx.console().info("would keep " + shown + " (it already exists)");
        } else {
            ctx.console().status("Kept", shown + " (it already exists)");
        }
    }
}

// The commit holds only brace's files; the user's may include secrets, so they choose what to add.
void report_uncommitted_files(Context& ctx, bool has_users_files) {
    if (has_users_files && !ctx.dry_run()) {
        ctx.console().info("your existing files are not committed; review them and add the ones "
                           "you want with `git add`");
    }
}

} // namespace

int run_init(Context& ctx, const InitRequest& request) {
    const std::filesystem::path folder =
        request.path ? absolute_from_cwd(ctx, *request.path) : ctx.cwd();
    require_folder(ctx, folder);
    const std::string name = workspace_name(folder, request);
    refuse_existing_project(ctx, folder);
    refuse_folder_inside_workspace(ctx, folder);
    const Member member = first_member(name, request.kind);
    InitPlan plan =
        plan_init(ctx, folder,
                  generate_workspace(
                      {.name = name, .cxx_std = request.cxx_std, .with_ci = request.ci}, member));
    const bool has_users_files = !is_empty_folder(folder);

    write_or_show_plan(ctx, plan.transaction, folder);
    report_kept_files(ctx, folder, plan.kept);
    // An existing repository is the user's; brace adds no commit to it (R3).
    if (request.vcs == Vcs::git && !entry_exists(folder / ".git")) {
        init_repository(ctx, folder, plan.transaction.new_file_paths());
        report_uncommitted_files(ctx, has_users_files);
    }
    if (!ctx.dry_run()) {
        const std::string entered = folder == ctx.cwd() ? std::string() : shown_path(ctx, folder);
        report_created_workspace(ctx, member, name, entered);
    }
    return 0;
}

} // namespace brace
