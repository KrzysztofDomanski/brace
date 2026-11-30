#include "bracelib/analysis.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view stop_with_stack_trace = "halt_on_error=1:print_stacktrace=1";
constexpr std::string_view detect_leaks = ":detect_leaks=1";

} // namespace

std::vector<std::pair<std::string, std::string>> sanitizer_env(const Environment& env,
                                                               const HostInfo& host) {
    std::vector<std::pair<std::string, std::string>> variables;
    if (!env.get("ASAN_OPTIONS")) {
        std::string options(stop_with_stack_trace);
        // LeakSanitizer ships with ASan only on Linux; elsewhere the option aborts the run.
        if (host.os == HostOs::linux) {
            options += detect_leaks;
        }
        variables.emplace_back("ASAN_OPTIONS", std::move(options));
    }
    if (!env.get("UBSAN_OPTIONS")) {
        variables.emplace_back("UBSAN_OPTIONS", std::string(stop_with_stack_trace));
    }
    return variables;
}

} // namespace brace
