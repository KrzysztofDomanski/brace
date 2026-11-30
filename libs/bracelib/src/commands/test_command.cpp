#include "bracelib/analysis.hpp"
#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/workspace.hpp"

#include <string>
#include <utility>
#include <vector>

namespace brace {

namespace {

// --sanitize picks the sanitizer's preset over the profile flags (design section 19).
std::string test_preset(const TestRequest& request, const Workspace& workspace) {
    if (request.sanitize) {
        return std::string(sanitizer_preset(*request.sanitize));
    }
    return select_preset(request.profile, workspace);
}

} // namespace

int run_test(Context& ctx, const TestRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const std::string preset = test_preset(request, workspace);
    require_available_preset(preset, ctx.host());
    std::vector<std::string> targets;
    if (request.member) {
        targets = member_build_targets(find_member(workspace, *request.member));
    }
    const int built = build_preset(
        ctx, workspace, preset,
        BuildOptions{
            .targets = std::move(targets), .jobs = {}, .verbose = false, .configuration = {}});
    if (built != 0) {
        return built;
    }
    TestSelection selection{.member = request.member,
                            .filter = request.filter,
                            .extra = request.ctest_args,
                            .configuration = {},
                            .env = {}};
    if (is_sanitizer_preset(preset)) {
        selection.env = sanitizer_env(ctx.env(), ctx.host());
    }
    return run_tests(ctx, workspace, preset, selection);
}

} // namespace brace
