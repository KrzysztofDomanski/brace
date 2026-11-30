#include "bracelib/member.hpp"

#include "bracelib/utf8.hpp"

#include <array>
#include <cstddef>

namespace brace {

namespace {

constexpr std::array all_kinds{MemberKind::app, MemberKind::static_library,
                               MemberKind::shared_library};
// The longest kind is six bytes; this is enough to see what was written instead.
constexpr std::size_t max_quoted_kind_length = 40;

} // namespace

std::string_view kind_manifest_name(MemberKind kind) noexcept {
    switch (kind) {
    case MemberKind::app:
        return "app";
    case MemberKind::static_library:
        return "static";
    case MemberKind::shared_library:
        return "shared";
    }
    // Reached only by casting an invalid value to MemberKind; GCC warns without a return here.
    return "app";
}

std::string_view kind_display_name(MemberKind kind) noexcept {
    switch (kind) {
    case MemberKind::app:
        return "app";
    case MemberKind::static_library:
        return "static library";
    case MemberKind::shared_library:
        return "shared library";
    }
    return "app";
}

MemberKind parse_kind(std::string_view manifest_value, const SourceLocation& location) {
    for (const MemberKind kind : all_kinds) {
        if (kind_manifest_name(kind) == manifest_value) {
            return kind;
        }
    }
    throw ManifestError(location, "unknown kind " +
                                      quoted_excerpt(manifest_value, max_quoted_kind_length) +
                                      R"(; use "app", "static" or "shared")");
}

bool is_library(MemberKind kind) noexcept {
    return kind != MemberKind::app;
}

std::filesystem::path default_member_path(std::string_view name, MemberKind kind) {
    return std::filesystem::path(is_library(kind) ? "libs" : "apps") / path_from_utf8(name);
}

std::vector<std::string> member_targets(const Member& member) {
    if (is_library(member.kind)) {
        return {member.name, member.name + "_tests", member.name + "_example_basic"};
    }
    return {member.name, member.name + "_core", member.name + "_tests"};
}

} // namespace brace
