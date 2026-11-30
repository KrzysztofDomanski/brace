#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/sources.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"
#include "command_steps.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view clang_format = "clang-format";
constexpr std::string_view clang_format_override = "BRACE_CLANG_FORMAT";
// With --Werror, clang-format names this warning for each line it would change; any other
// failure (a broken .clang-format, an unreadable file) has to be reported, not listed.
constexpr std::string_view violation_marker = "clang-format-violations";
constexpr std::size_t max_shown_output = 200;
constexpr int unformatted_files_found = 1;

std::string shown_from_root(const Workspace& workspace, const std::filesystem::path& file) {
    return generic_utf8_from_path(file.lexically_relative(workspace.root));
}

std::string first_line(std::string_view text) {
    return std::string(text.substr(0, text.find_first_of("\r\n")));
}

// True when clang-format would change the file; throws Error when it could not check it.
bool needs_formatting(Context& ctx, const Workspace& workspace, const std::string& program,
                      const std::filesystem::path& file) {
    const Command check{.program = program,
                        .args = {"--dry-run", "--Werror", file_arguments({file}).front()},
                        .working_dir = workspace.root,
                        .env = {}};
    ctx.console().command(check);
    const CapturedOutput result = ctx.runner().capture(check);
    if (result.exit_code == 0) {
        return false;
    }
    if (result.output.find(violation_marker) != std::string::npos) {
        return true;
    }
    throw Error(program + " could not check " + shown_from_root(workspace, file) + " (exit code " +
                std::to_string(result.exit_code) +
                "): " + shorten_utf8(first_line(result.output), max_shown_output));
}

int check_formatting(Context& ctx, const Workspace& workspace, const std::string& program,
                     const std::vector<std::filesystem::path>& files) {
    std::size_t unformatted = 0;
    for (const std::filesystem::path& file : files) {
        if (needs_formatting(ctx, workspace, program, file)) {
            ctx.console().info("not formatted: " + shown_from_root(workspace, file));
            ++unformatted;
        }
    }
    if (unformatted == 0) {
        if (!ctx.dry_run()) {
            ctx.console().status("Checked", std::to_string(files.size()) + " files, all formatted");
        }
        return 0;
    }
    ctx.console().error(std::to_string(unformatted) + " of " + std::to_string(files.size()) +
                        " files are not formatted; run `brace fmt` to format them");
    return unformatted_files_found;
}

int format_files(Context& ctx, const Workspace& workspace, const std::string& program,
                 const std::vector<std::filesystem::path>& files) {
    const Command format{
        .program = program, .args = {"-i"}, .working_dir = workspace.root, .env = {}};
    const int exit_code = run_in_batches(ctx, format, file_arguments(files));
    if (exit_code == 0 && !ctx.dry_run()) {
        ctx.console().status("Formatted", std::to_string(files.size()) + " files");
    }
    return exit_code;
}

} // namespace

int run_fmt(Context& ctx, const FmtRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const Member* only = request.member ? &find_member(workspace, *request.member) : nullptr;
    const std::string program = require_llvm_tool(ctx, clang_format, clang_format_override);
    const std::vector<std::filesystem::path> files = member_sources(workspace, only);
    if (files.empty()) {
        ctx.console().info("no source files to format");
        return 0;
    }
    if (request.check) {
        return check_formatting(ctx, workspace, program, files);
    }
    return format_files(ctx, workspace, program, files);
}

} // namespace brace
