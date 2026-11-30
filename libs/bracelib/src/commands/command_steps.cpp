#include "command_steps.hpp"

#include "bracelib/sources.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace brace {

namespace {

bool is_plain_shell_char(char c) noexcept {
    constexpr std::string_view plain_punctuation = "_-./:+@,";
    const auto byte = static_cast<unsigned char>(c);
    return byte >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || plain_punctuation.find(c) != std::string_view::npos;
}

// Double quotes around a folder with spaces or shell characters, so the `cd` line works when
// copied into sh, PowerShell or cmd.
std::string shell_word(const std::string& text) {
    return std::ranges::all_of(text, is_plain_shell_char) ? text : "\"" + text + "\"";
}

} // namespace

std::string shown_path(const Context& ctx, const std::filesystem::path& path) {
    const std::filesystem::path relative = path.lexically_relative(ctx.cwd());
    const bool below_cwd = !relative.empty() && *relative.begin() != "..";
    return generic_utf8_from_path(below_cwd ? relative : path);
}

std::string described_folder(const Context& ctx, const std::filesystem::path& folder) {
    if (folder == ctx.cwd()) {
        return "the current folder";
    }
    return "folder `" + shown_path(ctx, folder) + "`";
}

std::filesystem::path absolute_from_cwd(const Context& ctx, const std::filesystem::path& path) {
    std::filesystem::path absolute = (ctx.cwd() / path).lexically_normal();
    // lexically_normal keeps a trailing separator ("C:/a/b/"), whose filename is empty.
    if (!absolute.has_filename() && absolute.has_relative_path()) {
        absolute = absolute.parent_path();
    }
    return absolute;
}

bool is_empty_folder(const std::filesystem::path& folder) {
    std::error_code error;
    const std::filesystem::directory_iterator first(folder, error);
    return !error && first == std::filesystem::directory_iterator();
}

std::optional<std::filesystem::path> enclosing_workspace_root(const std::filesystem::path& folder) {
    if (!folder.has_relative_path()) {
        return std::nullopt;
    }
    return find_declared_workspace_root(folder.parent_path());
}

void write_or_show_plan(Context& ctx, FileTransaction& transaction,
                        const std::filesystem::path& root) {
    if (!ctx.dry_run()) {
        transaction.commit();
        return;
    }
    for (const std::filesystem::path& path : transaction.new_file_paths()) {
        ctx.console().info("would create " + shown_path(ctx, root / path));
    }
    for (const std::filesystem::path& path : transaction.replaced_paths()) {
        ctx.console().info("would update " + shown_path(ctx, root / path));
    }
}

Member first_member(std::string_view workspace_name, MemberKind kind) {
    return Member{.name = std::string(workspace_name),
                  .kind = kind,
                  .path = default_member_path(workspace_name, kind),
                  .deps = {}};
}

void report_created_workspace(Context& ctx, const Member& member, std::string_view workspace_name,
                              const std::string& folder_to_enter) {
    ctx.console().status("Created", std::string(kind_display_name(member.kind)) + " `" +
                                        member.name + "` in workspace `" +
                                        std::string(workspace_name) + "`");
    ctx.console().info("next steps:");
    if (!folder_to_enter.empty()) {
        ctx.console().info("  cd " + shell_word(folder_to_enter));
    }
    ctx.console().info(is_library(member.kind) ? "  brace test" : "  brace run");
}

std::string require_llvm_tool(const Context& ctx, std::string_view tool,
                              std::string_view variable) {
    const std::string program = tool_name_with_override(ctx.env(), tool, variable);
    const std::string name(variable);
    // tool_name_with_override treats an empty value as unset, and so does this check.
    const bool overridden = !ctx.env().get(variable).value_or("").empty();
    const std::string hint =
        overridden ? name + " names it; correct that path, or unset " + name + " to use " +
                         std::string(tool) + " from PATH"
                   : "install LLVM or set " + name + " to the path of " + std::string(tool);
    (void)require_tool(ctx.tools(), program, hint);
    return program;
}

int run_in_batches(Context& ctx, const Command& base, const std::vector<std::string>& files) {
    int first_failure = 0;
    for (const std::vector<std::string>& batch : batch_arguments(files, max_batch_length)) {
        Command command = base;
        command.args.insert(command.args.end(), batch.begin(), batch.end());
        ctx.console().command(command);
        const int exit_code = ctx.runner().run(command);
        if (first_failure == 0) {
            first_failure = exit_code;
        }
    }
    return first_failure;
}

} // namespace brace
