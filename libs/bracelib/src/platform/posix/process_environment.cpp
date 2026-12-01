#include "process_environment.hpp"

#ifdef __APPLE__
#include <crt_externs.h>
#else
#include <unistd.h>

// glibc and musl declare `environ` in <unistd.h> (g++ and clang++ always define _GNU_SOURCE), so
// declaring it there again would be redundant. The BSD C libraries do not all declare it.
#if defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): the C library owns it
extern "C" char** environ;
#endif
#endif

namespace brace {

namespace {

char** environment_pointer() noexcept {
#ifdef __APPLE__
    // macOS does not export `environ` to code outside the main executable.
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

} // namespace

std::vector<std::string_view> process_environment() {
    std::vector<std::string_view> entries;
    for (char* const* entry = environment_pointer(); entry != nullptr && *entry != nullptr;
         ++entry) {
        entries.emplace_back(*entry);
    }
    return entries;
}

std::string_view variable_name(std::string_view entry) noexcept {
    return entry.substr(0, entry.find('='));
}

} // namespace brace
