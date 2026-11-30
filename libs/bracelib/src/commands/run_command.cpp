#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

namespace {

// The example may come from a subfolder or a plain add_executable() that brace cannot see, so the
// declared list is only a hint once CMake has failed to build the target.
void warn_when_example_is_undeclared(Context& ctx, const Workspace& workspace,
                                     const Member& library, std::string_view example) {
    if (const std::optional<std::string> note =
            undeclared_example_note(workspace, library, example)) {
        ctx.console().warning(*note);
    }
}

} // namespace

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
        if (request.example) {
            warn_when_example_is_undeclared(ctx, workspace, *chosen.member, *request.example);
        }
        return built;
    }
    const std::filesystem::path executable =
        built_executable(ctx, workspace, preset, chosen.target);
    const Command program = make_command(utf8_from_path(executable), request.args);
    ctx.console().command(program);
    return ctx.runner().run(program);
}

} // namespace brace
