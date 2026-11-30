#include "bracelib/host.hpp"

namespace brace {

HostInfo detect_host() noexcept {
#if defined(_M_ARM64) || defined(__aarch64__)
    constexpr bool arm64 = true;
#else
    constexpr bool arm64 = false;
#endif
    return {.os = HostOs::windows, .arm64 = arm64};
}

} // namespace brace
