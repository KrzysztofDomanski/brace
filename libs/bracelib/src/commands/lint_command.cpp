#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/sources.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"
#include "command_steps.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view clang_tidy = "clang-tidy";
constexpr std::string_view clang_tidy_override = "BRACE_CLANG_TIDY";
constexpr std::string_view lint_preset = "dev";
constexpr std::string_view compilation_database = "compile_commands.json";

// Headers are checked through the HeaderFilterRegex in .clang-tidy when a translation unit
// includes them.
std::vector<std::filesystem::path> translation_units(const Workspace& workspace,
                                                     const Member* only) {
    std::vector<std::filesystem::path> files = member_sources(workspace, only);
    std::erase_if(files,
                  [](const std::filesystem::path& file) { return !is_translation_unit(file); });
    return files;
}

// CMake writes the database only with the Ninja and Makefile generators, so a build folder
// configured for Visual Studio has none.
void require_compilation_database(const Context& ctx, const std::filesystem::path& build_dir) {
    std::error_code error;
    if (ctx.dry_run() ||
        std::filesystem::is_regular_file(build_dir / compilation_database, error)) {
        return;
    }
    throw Error("build/" + std::string(lint_preset) + " has no " +
                std::string(compilation_database) +
                ", which CMake writes only for the Ninja and Makefile generators; install Ninja, "
                "then run `brace clean --profile " +
                std::string(lint_preset) + "` and `brace lint` again");
}

} // namespace

int run_lint(Context& ctx, const LintRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const Member* only = request.member ? &find_member(workspace, *request.member) : nullptr;
    const std::string program = require_llvm_tool(ctx, clang_tidy, clang_tidy_override);
    const int configured = ensure_configured(ctx, workspace, lint_preset);
    if (configured != 0) {
        return configured;
    }
    const std::filesystem::path build_dir = preset_build_dir(workspace, lint_preset);
    require_compilation_database(ctx, build_dir);
    const std::vector<std::filesystem::path> files = translation_units(workspace, only);
    if (files.empty()) {
        ctx.console().info("no .c, .cc, .cpp or .cxx files to lint");
        return 0;
    }
    Command tidy{
        .program = program,
        .args = {"-p", generic_utf8_from_path(build_dir.lexically_relative(workspace.root))},
        .working_dir = workspace.root,
        .env = {}};
    if (request.fix) {
        tidy.args.emplace_back("--fix");
    }
    const int exit_code = run_in_batches(ctx, tidy, file_arguments(files));
    if (exit_code == 0 && !ctx.dry_run()) {
        ctx.console().status("Linted", std::to_string(files.size()) + " files");
    }
    return exit_code;
}

} // namespace brace
