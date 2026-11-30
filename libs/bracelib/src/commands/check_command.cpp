#include "bracelib/analysis.hpp"
#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/workspace.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr int some_check_failed = 1;

// Each analysis runs through the command a user would type for it alone: `brace test
// --sanitize address`, `brace test --sanitize thread` or `brace valgrind`.
int run_step(Context& ctx, CheckKind kind) {
    if (kind == CheckKind::valgrind) {
        return run_valgrind(ctx, ValgrindRequest{});
    }
    TestRequest request;
    request.sanitize = kind == CheckKind::tsan ? Sanitizer::thread : Sanitizer::address;
    return run_test(ctx, request);
}

CheckResult timed_step(Context& ctx, CheckKind kind) {
    ctx.console().status("Checking", std::string(check_name(kind)));
    const auto start = std::chrono::steady_clock::now();
    int exit_code = 0;
    std::optional<std::string> error_message;
    // The one place brace catches an Error without rethrowing it: a step that cannot run (a
    // program that will not start, a damaged CMakeCache.txt) fails that step only, so the other
    // steps still run and the table shows each result.
    try {
        exit_code = run_step(ctx, kind);
    } catch (const Error& error) {
        error_message = error.what();
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    if (error_message) {
        return {.kind = kind,
                .status = StepStatus::failed,
                .detail = std::move(*error_message),
                .elapsed = elapsed};
    }
    if (ctx.dry_run()) {
        return {.kind = kind, .status = StepStatus::planned, .detail = {}, .elapsed = {}};
    }
    if (exit_code == 0) {
        return {.kind = kind, .status = StepStatus::passed, .detail = {}, .elapsed = elapsed};
    }
    return {.kind = kind,
            .status = StepStatus::failed,
            .detail = "exit code " + std::to_string(exit_code),
            .elapsed = elapsed};
}

} // namespace

int run_check(Context& ctx, const CheckRequest& request) {
    // Outside a workspace this fails before the plan looks for tools.
    (void)require_workspace(ctx.cwd());
    std::vector<CheckResult> results;
    for (const CheckStep& step : plan_check(ctx.host(), ctx.tools(), request.only)) {
        if (step.skip_reason) {
            results.push_back({.kind = step.kind,
                               .status = StepStatus::skipped,
                               .detail = *step.skip_reason,
                               .elapsed = {}});
            continue;
        }
        results.push_back(timed_step(ctx, step.kind));
    }
    ctx.console().table(check_table(results));
    const bool any_failed = std::ranges::any_of(
        results, [](const CheckResult& result) { return result.status == StepStatus::failed; });
    return any_failed ? some_check_failed : 0;
}

} // namespace brace
