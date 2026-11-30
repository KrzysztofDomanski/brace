#pragma once

#include <cstdint>

// GCC and Clang define a `linux` macro in GNU modes (-std=gnu++20), which would break the
// enumerator below. The build sets CMAKE_CXX_EXTENSIONS OFF; this says why if someone turns it on.
#ifdef linux
#error "the `linux` macro is defined; build with CMAKE_CXX_EXTENSIONS OFF (-std=c++20)"
#endif

namespace brace {

enum class HostOs : std::uint8_t { windows, linux, macos, other };

struct HostInfo {
    HostOs os = HostOs::other;
    bool arm64 = false;
};

// The platform brace was compiled for, which is the one it runs on. Implemented per OS under
// src/platform/ so no other file needs platform macros.
[[nodiscard]] HostInfo detect_host() noexcept;

} // namespace brace
