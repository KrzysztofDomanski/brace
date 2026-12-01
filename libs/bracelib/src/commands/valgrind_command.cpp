#include "bracelib/analysis.hpp"
#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

namespace {

// Valgrind needs a build without sanitizers, and `dev` is the one every workspace has.
constexpr std::string_view valgrind_preset = "dev";
constexpr std::string_view valgrind_program = "valgrind";

int run_app_under_valgrind(Context& ctx, const Workspace& workspace, const ValgrindRequest& request,
                           const std::filesystem::path& valgrind) {
    const RunTarget chosen = select_run_target(workspace, request.member, std::nullopt);
    const int built = build_preset(
        ctx, workspace, valgrind_preset,
        BuildOptions{
            .targets = {chosen.target}, .jobs = {}, .verbose = false, .configuration = {}});
    if (built != 0) {
        return built;
    }
    const std::filesystem::path executable =
        built_executable(ctx, workspace, valgrind_preset, chosen.target);
    const Command program = valgrind_app_command(valgrind, executable, request.args);
    ctx.console().command(program);
    return ctx.runner().run(program);
}

// The same build and ctest run as `brace test --profile dev`, under memcheck.
int run_tests_under_valgrind(Context& ctx, const Workspace& workspace,
                             const ValgrindRequest& request,
                             const std::filesystem::path& valgrind) {
    TestRequest test;
    test.profile.profile = std::string(valgrind_preset);
    test.member = request.member;
    test.ctest_args = memcheck_arguments(valgrind, preset_build_dir(workspace, valgrind_preset));
    test.ctest_args.insert(test.ctest_args.end(), request.args.begin(), request.args.end());
    return run_test(ctx, test);
}

} // namespace

int run_valgrind(Context& ctx, const ValgrindRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const std::filesystem::path valgrind =
        require_tool(ctx.tools(), valgrind_program, valgrind_install_hint);
    if (request.run_app) {
        return run_app_under_valgrind(ctx, workspace, request, valgrind);
    }
    return run_tests_under_valgrind(ctx, workspace, request, valgrind);
}

} // namespace brace
