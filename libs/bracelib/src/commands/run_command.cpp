#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <string>

namespace brace {

int run_run(Context& ctx, const RunRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const std::string preset = select_preset(request.profile, workspace);
    require_available_preset(preset, ctx.host());
    const RunTarget chosen = select_run_target(workspace, request.member, request.example);
    const int built = build_preset(
        ctx, workspace, preset,
        BuildOptions{
            .targets = {chosen.target}, .jobs = {}, .verbose = false, .configuration = {}});
    if (built != 0) {
        return built;
    }
    const std::filesystem::path executable =
        built_executable(ctx, workspace, preset, chosen.target);
    const Command program{
        .program = utf8_from_path(executable), .args = request.args, .working_dir = {}, .env = {}};
    ctx.console().command(program);
    return ctx.runner().run(program);
}

} // namespace brace
