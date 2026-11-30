#include "bracelib/analysis.hpp"
#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/safe_remove.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view coverage_preset = "coverage";
constexpr std::string_view gcc_counters_extension = ".gcda";

std::string shown_from_root(const Workspace& workspace, const std::filesystem::path& path) {
    return generic_utf8_from_path(path.lexically_relative(workspace.root));
}

// Each run starts from zero: llvm profiles of programs rebuilt since would not match them, and
// GCC adds every run's counts to the .gcda files, so lines covered only by a test removed since
// would stay covered.
void reset_coverage_counters(const Context& ctx, const Workspace& workspace) {
    if (ctx.dry_run()) {
        return;
    }
    const std::filesystem::path build_dir = real_build_folder(workspace, coverage_preset, {});
    remove_files_with_extension(ctx.files(), workspace, build_dir, gcc_counters_extension);
    remove_tree(
        ctx.files(), workspace,
        real_build_folder(workspace, coverage_preset, path_from_utf8(coverage_profiles_folder)));
}

// gcovr writes into the report folder but does not create it. Both tools would write through a
// report folder that is a link, so real_build_folder refuses one.
void create_report_folder(const Context& ctx, const Workspace& workspace) {
    const std::filesystem::path folder =
        real_build_folder(workspace, coverage_preset, path_from_utf8(coverage_report_folder));
    if (!ctx.dry_run() && !entry_exists(folder)) {
        ctx.files().create_directory(folder);
    }
}

int write_report(Context& ctx, const Workspace& workspace, const std::filesystem::path& build_dir) {
    const std::optional<CompilerInfo> compiler = read_cxx_compiler(build_dir);
    if (!compiler && ctx.dry_run()) {
        ctx.console().info("the report tool depends on the compiler, which is known only after "
                           "build/coverage is configured");
        return 0;
    }
    const std::string compiler_id = compiler ? compiler->id : std::string();
    const CoverageTools tools =
        compiler ? choose_coverage_tools(*compiler, ctx.tools()) : CoverageTools{};
    if (tools.tool == CoverageTool::none) {
        ctx.console().warning("no coverage report: " + coverage_install_hint(compiler_id) +
                              ", then run `brace coverage` again");
        return 0;
    }
    create_report_folder(ctx, workspace);
    for (const Command& command :
         coverage_report_commands(workspace, tools, build_dir, ctx.host())) {
        ctx.console().command(command);
        const int exit_code = ctx.runner().run(command);
        if (exit_code != 0) {
            return exit_code;
        }
    }
    if (!ctx.dry_run()) {
        ctx.console().status("Wrote", shown_from_root(workspace, coverage_report_index(build_dir)));
    }
    return 0;
}

} // namespace

int run_coverage(Context& ctx, const CoverageRequest& /*request*/) {
    const Workspace workspace = require_workspace(ctx.cwd());
    require_available_preset(coverage_preset, ctx.host());
    const int built = build_preset(ctx, workspace, coverage_preset, BuildOptions{});
    if (built != 0) {
        return built;
    }
    const std::filesystem::path build_dir = preset_build_dir(workspace, coverage_preset);
    reset_coverage_counters(ctx, workspace);
    const int tested = run_tests(ctx, workspace, coverage_preset,
                                 TestSelection{.member = {},
                                               .filter = {},
                                               .extra = {},
                                               .configuration = {},
                                               .env = {coverage_profile_env(build_dir)}});
    if (tested != 0) {
        return tested;
    }
    return write_report(ctx, workspace, build_dir);
}

} // namespace brace
