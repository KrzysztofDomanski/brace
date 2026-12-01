#include "bracelib/generator.hpp"

#include "bracelib/embedded_templates.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/names.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace brace {

namespace {

constexpr std::string_view workspace_set = "workspace";
constexpr std::string_view ci_workflow_folder = "dot-github/";
constexpr auto supported_standards = std::to_array({17, 20, 23});
constexpr std::size_t max_quoted_path_length = 64;

// Calls `visit(path_in_set, content)` for each embedded file of one template set.
void for_each_template(std::string_view set,
                       const std::function<void(std::string_view, std::string_view)>& visit) {
    const std::string prefix = std::string(set) + "/";
    for (const EmbeddedFile& file : embedded_templates()) {
        if (file.path.starts_with(prefix)) {
            visit(file.path.substr(prefix.size()), file.content);
        }
    }
}

// Render errors only give the line, so the template's own path is added here.
// The message is rethrown outside the handler: see the ASan note in the conventions.
[[nodiscard]] GeneratedFile render_embedded(std::string_view set, std::string_view path,
                                            std::string_view content, const TemplateVars& vars) {
    std::string failure;
    try {
        return {.relative_path = render_template_path(path, vars),
                .content = render_template(content, vars)};
    } catch (const Error& error) {
        failure = error.what();
    }
    throw Error("template " + std::string(set) + "/" + std::string(path) + ": " + failure);
}

[[nodiscard]] std::string link_deps_line(std::string_view workspace_name, const Member& member) {
    if (member.deps.empty()) {
        return {};
    }
    const std::string target = is_library(member.kind) ? member.name : member.name + "_core";
    std::string line = "target_link_libraries(" + target + " PUBLIC";
    for (const std::string& dep : member.deps) {
        line += " " + std::string(workspace_name) + "::" + dep;
    }
    line += ")";
    return line;
}

[[nodiscard]] bool is_plain_path_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-' || c == '/';
}

// Member files are joined onto the workspace root, so a path that is absolute or climbs out with
// ".." would write outside the workspace.
void check_member_path_stays_inside(const Member& member) {
    const std::filesystem::path& path = member.path;
    const bool escapes = path.empty() || path.has_root_name() || path.has_root_directory() ||
                         std::ranges::any_of(path, [](const std::filesystem::path& segment) {
                             return segment == "." || segment == "..";
                         });
    if (escapes) {
        throw Error("member path `" + generic_utf8_from_path(path) +
                    "` must be relative to the workspace root and must not use `.` or `..`");
    }
}

} // namespace

std::string cmake_member_path(const std::filesystem::path& member_path) {
    // libstdc++ folds repeated separators in the generic form, so `//` is looked for in the native
    // form as well.
    const std::string path = generic_utf8_from_path(member_path);
    const bool plain = !path.empty() && !member_path.is_absolute() && !path.starts_with('/') &&
                       !path.ends_with('/') && path.find("//") == std::string::npos &&
                       utf8_from_path(member_path).find("//") == std::string::npos &&
                       std::ranges::all_of(path, is_plain_path_char);
    if (!plain) {
        throw Error("member path " + quoted_excerpt(path, max_quoted_path_length) +
                    " must be relative and use only letters, digits, `_`, `-` and `/`");
    }
    return path;
}

TemplateVars workspace_vars(const WorkspaceSpec& spec) {
    if (std::ranges::find(supported_standards, spec.cxx_std) == supported_standards.end()) {
        throw Error("C++ standard " + std::to_string(spec.cxx_std) +
                    " is not supported; use 17, 20 or 23");
    }
    validate_name(spec.name, "workspace name");
    return {
        {"WS", spec.name},
        {"WS_UPPER", macro_prefix(spec.name)},
        {"STD", std::to_string(spec.cxx_std)},
    };
}

TemplateVars member_vars(std::string_view workspace_name, const Member& member) {
    validate_name(workspace_name, "workspace name");
    validate_name(member.name, "member name");
    for (const std::string& dep : member.deps) {
        validate_name(dep, "dependency name");
    }
    TemplateVars vars{
        {"WS", std::string(workspace_name)},
        {"NAME", member.name},
        {"NAME_ID", cpp_identifier(member.name)},
        {"NAME_UPPER", macro_prefix(member.name)},
        {"LINK_DEPS", link_deps_line(workspace_name, member)},
    };
    if (member.kind == MemberKind::static_library) {
        vars.emplace("LIB_TYPE", "STATIC");
    } else if (member.kind == MemberKind::shared_library) {
        vars.emplace("LIB_TYPE", "SHARED");
    }
    return vars;
}

FileSet generate_workspace(const WorkspaceSpec& spec, const Member& first_member) {
    TemplateVars vars = workspace_vars(spec);
    vars.emplace("MEMBER_PATH", cmake_member_path(first_member.path));

    FileSet files;
    for_each_template(workspace_set, [&](std::string_view path, std::string_view content) {
        if (!spec.with_ci && path.starts_with(ci_workflow_folder)) {
            return;
        }
        files.push_back(render_embedded(workspace_set, path, content, vars));
    });
    FileSet member_files = generate_member(spec.name, first_member);
    files.insert(files.end(), std::make_move_iterator(member_files.begin()),
                 std::make_move_iterator(member_files.end()));
    return files;
}

FileSet generate_member(std::string_view workspace_name, const Member& member) {
    check_member_path_stays_inside(member);
    const TemplateVars vars = member_vars(workspace_name, member);
    FileSet files;
    // Member template sets are named after the manifest kind: app, static, shared.
    const std::string_view set = kind_manifest_name(member.kind);
    for_each_template(set, [&](std::string_view path, std::string_view content) {
        GeneratedFile file = render_embedded(set, path, content, vars);
        file.relative_path = member.path / file.relative_path;
        files.push_back(std::move(file));
    });
    return files;
}

} // namespace brace
