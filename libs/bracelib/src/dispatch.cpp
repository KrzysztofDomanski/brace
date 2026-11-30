#include "bracelib/dispatch.hpp"

#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"

#include <string>
#include <string_view>
#include <variant>

namespace brace {

namespace {

// The CLI already parses these commands so `brace --help` documents all of them. Until each one
// has its command file, asking for it fails here, in this one place.
[[noreturn]] void refuse_unavailable(std::string_view command) {
    throw Error("`brace " + std::string(command) + "` is not available in this build of brace yet");
}

struct CommandRunner {
    Context* ctx;

    int operator()(const NewRequest& request) const { return run_new(*ctx, request); }
    int operator()(const InitRequest& request) const { return run_init(*ctx, request); }
    int operator()(const AddRequest& request) const { return run_add(*ctx, request); }
    int operator()(const BuildRequest& request) const { return run_build(*ctx, request); }
    int operator()(const RunRequest& request) const { return run_run(*ctx, request); }
    int operator()(const TestRequest& request) const { return run_test(*ctx, request); }
    int operator()(const ValgrindRequest& /*request*/) const { refuse_unavailable("valgrind"); }
    int operator()(const CheckRequest& /*request*/) const { refuse_unavailable("check"); }
    int operator()(const FmtRequest& /*request*/) const { refuse_unavailable("fmt"); }
    int operator()(const LintRequest& /*request*/) const { refuse_unavailable("lint"); }
    int operator()(const CoverageRequest& /*request*/) const { refuse_unavailable("coverage"); }
    int operator()(const CleanRequest& request) const { return run_clean(*ctx, request); }
};

} // namespace

int dispatch(Context& ctx, const Request& request) {
    return std::visit(CommandRunner{.ctx = &ctx}, request);
}

} // namespace brace
