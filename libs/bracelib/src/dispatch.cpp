#include "bracelib/dispatch.hpp"

#include "bracelib/commands.hpp"

#include <variant>

namespace brace {

namespace {

struct CommandRunner {
    Context* ctx;

    int operator()(const NewRequest& request) const { return run_new(*ctx, request); }
    int operator()(const InitRequest& request) const { return run_init(*ctx, request); }
    int operator()(const AddRequest& request) const { return run_add(*ctx, request); }
    int operator()(const BuildRequest& request) const { return run_build(*ctx, request); }
    int operator()(const RunRequest& request) const { return run_run(*ctx, request); }
    int operator()(const TestRequest& request) const { return run_test(*ctx, request); }
    int operator()(const ValgrindRequest& request) const { return run_valgrind(*ctx, request); }
    int operator()(const CheckRequest& request) const { return run_check(*ctx, request); }
    int operator()(const FmtRequest& request) const { return run_fmt(*ctx, request); }
    int operator()(const LintRequest& request) const { return run_lint(*ctx, request); }
    int operator()(const CoverageRequest& request) const { return run_coverage(*ctx, request); }
    int operator()(const CleanRequest& request) const { return run_clean(*ctx, request); }
};

} // namespace

int dispatch(Context& ctx, const Request& request) {
    return std::visit(CommandRunner{.ctx = &ctx}, request);
}

} // namespace brace
