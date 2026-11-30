#include "bracelib/presets.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

namespace {

constexpr std::size_t max_quoted_length = 64;

[[nodiscard]] std::string_view os_name(HostOs os) noexcept {
    switch (os) {
    case HostOs::windows:
        return "Windows";
    case HostOs::linux:
        return "Linux";
    case HostOs::macos:
        return "macOS";
    case HostOs::other:
        break;
    }
    return "this system";
}

} // namespace

void validate_preset_name(std::string_view name) {
    if (!is_preset_name(name)) {
        throw UsageError("--profile " + quoted_excerpt(name, max_quoted_length) +
                         " is not a preset name; use letters, digits, `_` and `-` only");
    }
}

std::string select_preset(const ProfileFlags& flags, const Workspace& workspace) {
    const int chosen = (flags.release ? 1 : 0) + (flags.dist ? 1 : 0) + (flags.profile ? 1 : 0);
    if (chosen > 1) {
        throw UsageError("use only one of --release, --dist and --profile");
    }
    if (flags.profile) {
        validate_preset_name(*flags.profile);
        return *flags.profile;
    }
    if (flags.release) {
        return "release";
    }
    if (flags.dist) {
        return "dist";
    }
    return workspace.default_profile;
}

std::string_view sanitizer_preset(Sanitizer sanitizer) noexcept {
    switch (sanitizer) {
    case Sanitizer::address:
    case Sanitizer::undefined:
        return "asan";
    case Sanitizer::thread:
        return "tsan";
    case Sanitizer::memory:
        return "msan";
    }
    return "asan";
}

bool is_sanitizer_preset(std::string_view preset) noexcept {
    return preset == "asan" || preset == "tsan" || preset == "msan";
}

std::optional<std::string> preset_unavailable_reason(std::string_view preset,
                                                     const HostInfo& host) {
    if (preset == "tsan" && host.os == HostOs::windows) {
        return "ThreadSanitizer is not available on Windows; use the `asan` preset (`brace test "
               "--sanitize address`) instead";
    }
    if (preset == "msan" && host.os != HostOs::linux) {
        return "MemorySanitizer needs Clang on Linux and is not available on " +
               std::string(os_name(host.os)) +
               "; use the `asan` preset (`brace test --sanitize address`) instead";
    }
    if (preset == "coverage" && host.os == HostOs::windows) {
        return std::string("the coverage preset needs GCC or Clang on Linux or macOS and is not "
                           "available on Windows; run `brace coverage` on Linux, macOS or WSL");
    }
    return std::nullopt;
}

void require_available_preset(std::string_view preset, const HostInfo& host) {
    if (const std::optional<std::string> reason = preset_unavailable_reason(preset, host)) {
        throw Error(*reason);
    }
}

std::filesystem::path build_root(const Workspace& workspace) {
    return workspace.root / build_folder_name;
}

std::filesystem::path preset_build_dir(const Workspace& workspace, std::string_view preset) {
    return build_root(workspace) / path_from_utf8(preset);
}

} // namespace brace
