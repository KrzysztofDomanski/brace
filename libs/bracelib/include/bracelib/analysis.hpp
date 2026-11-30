#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/host.hpp"

#include <string>
#include <utility>
#include <vector>

namespace brace {

// Sanitizer options for a test run under a sanitizer preset: ASAN_OPTIONS and UBSAN_OPTIONS
// that stop at the first error with a stack trace, plus leak detection where LeakSanitizer
// works (Linux). A variable the user already set, even to an empty value, is left out so
// theirs wins.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> sanitizer_env(const Environment& env,
                                                                             const HostInfo& host);

} // namespace brace
