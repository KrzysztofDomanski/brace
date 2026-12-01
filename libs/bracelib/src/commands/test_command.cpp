#include "bracelib/analysis.hpp"
#include "bracelib/cmake_driver.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::size_t max_quoted_filter_length = 64;

// --sanitize picks the sanitizer's preset over the profile flags (design section 19).
std::string test_preset(const TestRequest& request, const Workspace& workspace) {
    if (request.sanitize) {
        return std::string(sanitizer_preset(*request.sanitize));
    }
    return select_preset(request.profile, workspace);
}

// ctest exits 0 when -R matches nothing, which reads as a passing run.
void warn_when_no_test_matched(Context& ctx, const Workspace& workspace, std::string_view preset,
                               const TestSelection& selection) {
    if (!selection.filter || count_selected_tests(ctx, workspace, preset, selection) != 0) {
        return;
    }
    const std::string filter = quoted_excerpt(*selection.filter, max_quoted_filter_length);
    if (selection.member) {
        ctx.console().warning("no test of `" + *selection.member + "` matches " + filter +
                              ", so no tests ran; list the names with `brace test -p " +
                              *selection.member + " -- -N`");
        return;
    }
    ctx.console().warning("no test name matches " + filter +
                          ", so no tests ran; list the names with `brace test -- -N`");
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
    const int tested = run_tests(ctx, workspace, preset, selection);
    if (tested == 0 && selection.filter) {
        warn_when_no_test_matched(ctx, workspace, preset, selection);
    }
    return tested;
}

} // namespace brace
