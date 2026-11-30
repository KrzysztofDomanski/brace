#pragma once

#include "bracelib/host.hpp"
#include "bracelib/names.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace brace {

// The folder under the workspace root that holds every preset's build, and that `brace clean`
// deletes.
inline constexpr std::string_view build_folder_name = "build";

// Throws UsageError "--profile `x` is not a preset name; ..." unless is_preset_name.
void validate_preset_name(std::string_view name);

// The preset the profile flags ask for: --profile, else `release` for --release, `dist` for
// --dist, else the workspace default. Throws UsageError when more than one flag is set or the
// --profile value is not a preset name.
[[nodiscard]] std::string select_preset(const ProfileFlags& flags, const Workspace& workspace);

// address and undefined share the combined `asan` build; thread is `tsan`, memory is `msan`.
[[nodiscard]] std::string_view sanitizer_preset(Sanitizer sanitizer) noexcept;

// True for the presets built with a sanitizer, whose test runs get sanitizer options.
[[nodiscard]] bool is_sanitizer_preset(std::string_view preset) noexcept;

// Why the preset cannot work on this host, e.g. "ThreadSanitizer is not available on Windows",
// or nothing when it can. The generated CMakePresets.json hides the same presets with
// conditions, so CMake would only say that no such preset exists.
[[nodiscard]] std::optional<std::string> preset_unavailable_reason(std::string_view preset,
                                                                   const HostInfo& host);

// Throws Error with the reason when preset_unavailable_reason gives one.
void require_available_preset(std::string_view preset, const HostInfo& host);

// <root>/build.
[[nodiscard]] std::filesystem::path build_root(const Workspace& workspace);

// <root>/build/<preset>, where the generated presets put each build.
[[nodiscard]] std::filesystem::path preset_build_dir(const Workspace& workspace,
                                                     std::string_view preset);

} // namespace brace
