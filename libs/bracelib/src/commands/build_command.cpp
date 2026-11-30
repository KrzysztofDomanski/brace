#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/workspace.hpp"

#include <string>
#include <utility>

namespace brace {

int run_build(Context& ctx, const BuildRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const std::string preset = select_preset(request.profile, workspace);
    require_available_preset(preset, ctx.host());
    BuildOptions options{
        .targets = {}, .jobs = request.jobs, .verbose = request.verbose, .configuration = {}};
    if (request.member) {
        options.targets = member_build_targets(find_member(workspace, *request.member));
    }
    if (request.target) {
        options.targets.push_back(*request.target);
    }
    return build_preset(ctx, workspace, preset, std::move(options));
}

} // namespace brace
