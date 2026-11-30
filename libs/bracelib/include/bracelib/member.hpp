#pragma once

#include "bracelib/errors.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

enum class MemberKind : std::uint8_t { app, static_library, shared_library };

// The `kind` value in a member's brace.toml: "app", "static" or "shared".
[[nodiscard]] std::string_view kind_manifest_name(MemberKind kind) noexcept;

// The kind in user-facing messages: "app", "static library" or "shared library".
[[nodiscard]] std::string_view kind_display_name(MemberKind kind) noexcept;

// Reads a `kind` value from a member manifest. Throws ManifestError at `location` for any value
// other than "app", "static" or "shared".
[[nodiscard]] MemberKind parse_kind(std::string_view manifest_value,
                                    const SourceLocation& location);

[[nodiscard]] bool is_library(MemberKind kind) noexcept;

// Values read from brace.toml are untrusted: the loader passes `name` through validate_name and
// rejects a `path` that is absolute, contains `..` or resolves outside the workspace root.
struct Member {
    std::string name;
    MemberKind kind = MemberKind::app;
    std::filesystem::path path;    // relative to the workspace root, e.g. "libs/core"
    std::vector<std::string> deps; // only set while generating a new member; not stored in toml
};

// Where `new` and `add` put a member unless --path says otherwise: apps/<name> for an app,
// libs/<name> for a library.
[[nodiscard]] std::filesystem::path default_member_path(std::string_view name, MemberKind kind);

// The CMake targets a member creates. An app: <name>, <name>_core, <name>_tests.
// A library: <name>, <name>_tests, <name>_example_basic. The case of the name is kept; compare
// these with other members' targets ignoring case (D3).
[[nodiscard]] std::vector<std::string> member_targets(const Member& member);

} // namespace brace
