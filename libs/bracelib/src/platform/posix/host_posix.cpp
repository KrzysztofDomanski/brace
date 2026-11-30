#include "bracelib/host.hpp"

namespace brace {

HostInfo detect_host() noexcept {
#if defined(__APPLE__)
    constexpr HostOs os = HostOs::macos;
#elif defined(__linux__)
    constexpr HostOs os = HostOs::linux;
#else
    constexpr HostOs os = HostOs::other;
#endif
#if defined(__aarch64__) || defined(__arm64__)
    constexpr bool arm64 = true;
#else
    constexpr bool arm64 = false;
#endif
    return {.os = os, .arm64 = arm64};
}

} // namespace brace
