#include "bracelib/workspace.hpp"

#include "bracelib/capped_read.hpp"
#include "bracelib/cmake_edit.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/file_tree.hpp"
#include "bracelib/names.hpp"
#include "bracelib/toml.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace brace {

namespace {

constexpr std::array supported_standards{17, 20, 23};
constexpr int default_standard = 20;
constexpr std::string_view default_version = "0.1.0";
constexpr std::string_view default_profile = "dev";
constexpr std::size_t max_quoted_path_length = 64;
// A brace.toml is a few hundred bytes. The cap stops a hostile checkout from making brace read a
// file of any size into memory.
constexpr std::size_t max_manifest_bytes = std::size_t{1024} * 1024;

// `file` is where the manifest is on disk; `shown_as` is how error messages name it.
std::string read_manifest_text(const std::filesystem::path& file,
                               const std::filesystem::path& shown_as) {
    std::optional<std::string> text = read_capped(file, max_manifest_bytes);
    if (!text) {
        throw ManifestError({.file = shown_as},
                            "the file is larger than 1 MiB, far more than a brace.toml "
                            "needs; check that it is the right file");
    }
    return std::move(*text);
}

bool is_existing_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

// A regular file, not a link to one.
bool is_regular_file_itself(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::symlink_status(file, error).type() ==
           std::filesystem::file_type::regular;
}

bool is_symbolic_link(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_symlink(std::filesystem::symlink_status(file, error));
}

// The member folder is checked to stay inside the root, but a manifest that is itself a link
// could still point anywhere, and parse errors quote the text they fail on.
void refuse_linked_manifest(const std::filesystem::path& file,
                            const std::filesystem::path& shown_as) {
    if (is_symbolic_link(file)) {
        throw ManifestError({.file = shown_as},
                            "the manifest is a symbolic link; replace it with a regular file");
    }
}

TomlDocument read_manifest(const std::filesystem::path& file,
                           const std::filesystem::path& shown_as) {
    refuse_linked_manifest(file, shown_as);
    return parse_toml(read_manifest_text(file, shown_as), shown_as);
}

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    std::filesystem::path normal = std::filesystem::absolute(path).lexically_normal();
    // lexically_normal keeps a trailing separator ("C:/a/b/"), whose parent is "C:/a/b" again.
    if (!normal.has_filename() && normal.has_relative_path()) {
        normal = normal.parent_path();
    }
    return normal;
}

std::string in_backticks(std::string_view text) {
    return quoted_excerpt(text, max_quoted_path_length);
}

SourceLocation location_of(const TomlDocument& document, std::string_view table,
                           std::string_view key) {
    const TomlValue* value = document.find(table, key);
    return {.file = document.file(), .line = value == nullptr ? 0 : value->first_line};
}

// validate_name throws UsageError, which would make the CLI blame the command line; a bad name
// in a manifest is reported at its line instead. The ManifestError is thrown after the handler
// ends because clang's AddressSanitizer on Windows aborts on a throw inside a catch block.
void validate_manifest_name(std::string_view name, std::string_view what,
                            const SourceLocation& location) {
    std::string problem;
    try {
        validate_name(name, what);
    } catch (const UsageError& error) {
        problem = error.what();
    }
    if (!problem.empty()) {
        throw ManifestError(location, problem);
    }
}

// Windows drops a trailing dot or space, so `libs/a.` would open `libs/a`. Refusing both also
// rules out `.` and `..`. A leading `-` or `@` is refused because member paths begin the file
// arguments that brace and CMake pass to tools, which would read `--files=x/a.cpp` as an option
// and `@x/a.cpp` as a response file.
bool is_safe_path_segment(std::string_view segment) {
    return !segment.empty() && segment.front() != '-' && segment.front() != '@' &&
           segment.back() != '.' && segment.back() != ' ' &&
           std::ranges::none_of(
               segment, [](char c) { return is_ascii_control(c) || c == '\\' || c == ':'; });
}

// Relative, `/`-separated and free of `.`, `..`, drive letters and control characters, so the
// path cannot name anything outside the root before links are considered.
bool is_safe_member_path(std::string_view path) {
    while (true) {
        const std::size_t slash = path.find('/');
        if (!is_safe_path_segment(path.substr(0, slash))) {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        path.remove_prefix(slash + 1);
    }
}

std::filesystem::path member_path(const std::filesystem::path& root, std::string_view entry,
                                  const SourceLocation& location) {
    if (const std::optional<std::string> problem = member_path_problem(root, entry)) {
        throw ManifestError(location, *problem);
    }
    return path_from_utf8(entry);
}

Member load_member(const std::filesystem::path& root, std::string_view entry,
                   const SourceLocation& listed_at) {
    Member member;
    member.path = member_path(root, entry, listed_at);
    const std::filesystem::path manifest = member.path / manifest_file_name;
    refuse_linked_manifest(root / manifest, manifest);
    if (!is_existing_file(root / manifest)) {
        throw ManifestError(listed_at, generic_utf8_from_path(manifest) +
                                           " not found; create it, or remove " +
                                           in_backticks(entry) + " from members");
    }
    const TomlDocument document =
        parse_toml(read_manifest_text(root / manifest, manifest), manifest);
    member.name = document.require_string("package", "name");
    validate_manifest_name(member.name, "member name", location_of(document, "package", "name"));
    member.kind = parse_kind(document.require_string("package", "kind"),
                             location_of(document, "package", "kind"));
    return member;
}

std::vector<Member> load_members(const std::filesystem::path& root, const TomlDocument& document) {
    const std::vector<std::string> entries = document.require_string_array("workspace", "members");
    const SourceLocation listed_at = location_of(document, "workspace", "members");
    std::set<std::string, std::less<>> seen_paths;
    std::vector<Member> members;
    for (const std::string& entry : entries) {
        if (!seen_paths.insert(entry).second) {
            throw ManifestError(listed_at, in_backticks(entry) +
                                               " is listed twice in members; remove one entry");
        }
        Member member = load_member(root, entry, listed_at);
        const auto same_name = std::ranges::find_if(members, [&](const Member& other) {
            return lower_ascii(other.name) == lower_ascii(member.name);
        });
        if (same_name != members.end()) {
            throw ManifestError({.file = member.path / manifest_file_name},
                                "members " + generic_utf8_from_path(same_name->path) + " and " +
                                    generic_utf8_from_path(member.path) + " are both named " +
                                    in_backticks(member.name) + "; rename one of them");
        }
        members.push_back(std::move(member));
    }
    return members;
}

int read_standard(const TomlDocument& document) {
    const std::optional<std::int64_t> value = document.optional_integer("workspace", "std");
    if (!value) {
        return default_standard;
    }
    if (std::ranges::find(supported_standards, *value) == supported_standards.end()) {
        throw ManifestError(location_of(document, "workspace", "std"),
                            "`std` must be 17, 20 or 23");
    }
    return static_cast<int>(*value);
}

std::string read_default_profile(const TomlDocument& document) {
    const std::optional<std::string> profile = document.optional_string("profile", "default");
    if (!profile) {
        return std::string(default_profile);
    }
    if (!is_preset_name(*profile)) {
        throw ManifestError(location_of(document, "profile", "default"),
                            "`default` in [profile] must be a preset name made of letters, "
                            "digits, `_` and `-`, such as \"dev\"");
    }
    return *profile;
}

bool has_workspace_table(const std::filesystem::path& manifest) {
    return read_manifest(manifest, manifest).has_table("workspace");
}

bool declares_workspace(const std::filesystem::path& manifest) {
    if (!is_regular_file_itself(manifest)) {
        return false;
    }
    const std::optional<std::string> text = read_capped(manifest, max_manifest_bytes);
    return text && declares_table(*text, "workspace");
}

// The first folder from `start` upwards, `start` included, whose brace.toml satisfies
// `is_workspace_manifest`.
template <typename Predicate>
std::optional<std::filesystem::path> first_folder_upwards(const std::filesystem::path& start,
                                                          Predicate is_workspace_manifest) {
    std::filesystem::path folder = normalized_absolute(start);
    while (true) {
        if (is_workspace_manifest(folder / manifest_file_name)) {
            return folder;
        }
        if (!folder.has_relative_path()) {
            return std::nullopt;
        }
        folder = folder.parent_path();
    }
}

// "a, b, c"
std::string joined_names(const std::vector<const Member*>& members) {
    std::vector<std::string> names;
    names.reserve(members.size());
    for (const Member* member : members) {
        names.push_back(member->name);
    }
    return comma_separated(names);
}

std::string member_names(const Workspace& workspace) {
    std::vector<const Member*> members;
    members.reserve(workspace.members.size());
    for (const Member& member : workspace.members) {
        members.push_back(&member);
    }
    return joined_names(members);
}

// The library whose example runs: the `-p` member, or the only library in the workspace.
const Member& example_owner(const Workspace& workspace, const std::optional<std::string>& member) {
    if (member) {
        const Member& chosen = find_member(workspace, *member);
        if (!is_library(chosen.kind)) {
            throw UsageError("`" + chosen.name + "` is an app and has no examples; run it with " +
                             "`brace run -p " + chosen.name + "`, or pass a library to -p");
        }
        return chosen;
    }
    std::vector<const Member*> libraries;
    for (const Member& candidate : workspace.members) {
        if (is_library(candidate.kind)) {
            libraries.push_back(&candidate);
        }
    }
    if (libraries.empty()) {
        throw Error("the workspace has no library members, so there is no example to run; add one "
                    "with `brace add <name> --static`");
    }
    if (libraries.size() > 1) {
        throw UsageError("the workspace has several libraries; choose one with -p: " +
                         joined_names(libraries));
    }
    return *libraries.front();
}

RunTarget app_to_run(const Workspace& workspace, const std::optional<std::string>& member) {
    if (member) {
        const Member& chosen = find_member(workspace, *member);
        if (is_library(chosen.kind)) {
            throw UsageError("`" + chosen.name + "` is a " +
                             std::string(kind_display_name(chosen.kind)) +
                             " and has nothing to run; run its example with `brace run -p " +
                             chosen.name + " --example basic`");
        }
        return {.member = &chosen, .target = chosen.name};
    }
    const std::vector<const Member*> apps = app_members(workspace);
    if (apps.empty()) {
        throw Error("the workspace has no app members; add one with `brace add <name> --app`, "
                    "or run a library's example with --example");
    }
    if (apps.size() > 1) {
        throw UsageError("the workspace has several apps; choose one with -p: " +
                         joined_names(apps));
    }
    return {.member = apps.front(), .target = apps.front()->name};
}

} // namespace

std::optional<std::string> member_path_problem(const std::filesystem::path& root,
                                               std::string_view entry) {
    if (!is_safe_member_path(entry)) {
        return "member path " + in_backticks(entry) +
               " must be a relative path such as `libs/core`: folder names joined by single "
               "`/`, with no `.`, `..`, `\\` or `:`, no name starting with `-` or `@`, and no "
               "name ending in `.` or a space";
    }
    if (!is_strictly_inside(std::filesystem::weakly_canonical(root / path_from_utf8(entry)),
                            std::filesystem::weakly_canonical(root))) {
        return "member path " + in_backticks(entry) +
               " leads outside the workspace through a link; move the member inside the "
               "workspace";
    }
    return std::nullopt;
}

std::string read_root_file(const std::filesystem::path& root, std::string_view name) {
    const std::filesystem::path file = root / name;
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::symlink_status(file, error).type();
    if (type == std::filesystem::file_type::symlink) {
        throw Error(std::string(name) +
                    " in the workspace root is a symbolic link; replace it with a regular file");
    }
    if (type != std::filesystem::file_type::regular) {
        throw Error(std::string(name) +
                    " in the workspace root is missing or not a regular file; restore it from "
                    "version control");
    }
    std::optional<std::string> text = read_capped(file, max_manifest_bytes);
    if (!text) {
        throw Error(std::string(name) +
                    " in the workspace root is larger than 1 MiB; check that it is the right file");
    }
    return std::move(*text);
}

std::optional<std::string> undeclared_example_note(const Workspace& workspace,
                                                   const Member& library,
                                                   std::string_view example) {
    const std::filesystem::path cmake_lists = library.path / "CMakeLists.txt";
    const std::filesystem::path file = workspace.root / cmake_lists;
    if (!is_regular_file_itself(file)) {
        return std::nullopt;
    }
    const std::optional<std::string> text = read_capped(file, max_manifest_bytes);
    const std::optional<std::vector<std::string>> examples =
        text ? declared_examples(*text, library.name) : std::nullopt;
    if (!examples || std::ranges::find(*examples, example) != examples->end()) {
        return std::nullopt;
    }
    const std::string shown_file = generic_utf8_from_path(cmake_lists);
    if (examples->empty()) {
        return shown_file + " adds no examples for " + in_backticks(library.name) +
               "; add one there with brace_add_example()";
    }
    return shown_file + " adds no example named " + in_backticks(example) +
           "; the examples it adds: " + comma_separated(*examples);
}

std::optional<std::filesystem::path> find_workspace_root(const std::filesystem::path& start) {
    return first_folder_upwards(start, [](const std::filesystem::path& manifest) {
        return is_existing_file(manifest) && has_workspace_table(manifest);
    });
}

std::optional<std::filesystem::path>
find_declared_workspace_root(const std::filesystem::path& start) {
    return first_folder_upwards(start, declares_workspace);
}

Workspace load_workspace(const std::filesystem::path& root) {
    const std::filesystem::path manifest(manifest_file_name);
    const TomlDocument document = read_manifest(root / manifest, manifest);
    if (!document.has_table("workspace")) {
        throw ManifestError({.file = manifest},
                            "missing the [workspace] table; add it with `name` and `members`");
    }
    Workspace workspace;
    workspace.root = normalized_absolute(root);
    workspace.name = document.require_string("workspace", "name");
    validate_manifest_name(workspace.name, "workspace name",
                           location_of(document, "workspace", "name"));
    workspace.version =
        document.optional_string("workspace", "version").value_or(std::string(default_version));
    workspace.cxx_std = read_standard(document);
    workspace.default_profile = read_default_profile(document);
    workspace.members = load_members(workspace.root, document);
    return workspace;
}

Workspace require_workspace(const std::filesystem::path& cwd) {
    const std::optional<std::filesystem::path> root = find_workspace_root(cwd);
    if (!root) {
        throw Error("not inside a brace workspace (no brace.toml with [workspace] in this folder "
                    "or above it); run `brace new <name>` or `brace init` first");
    }
    return load_workspace(*root);
}

const Member& find_member(const Workspace& workspace, std::string_view name) {
    const auto member = std::ranges::find(workspace.members, name, &Member::name);
    if (member != workspace.members.end()) {
        return *member;
    }
    if (workspace.members.empty()) {
        throw UsageError("no member named " + in_backticks(name) +
                         "; the workspace has no members yet, add one with `brace add`");
    }
    throw UsageError("no member named " + in_backticks(name) +
                     ". Members: " + member_names(workspace));
}

std::vector<const Member*> app_members(const Workspace& workspace) {
    std::vector<const Member*> apps;
    for (const Member& member : workspace.members) {
        if (member.kind == MemberKind::app) {
            apps.push_back(&member);
        }
    }
    return apps;
}

RunTarget select_run_target(const Workspace& workspace, const std::optional<std::string>& member,
                            const std::optional<std::string>& example) {
    if (!example) {
        return app_to_run(workspace, member);
    }
    validate_name(*example, "example name");
    const Member& owner = example_owner(workspace, member);
    return {.member = &owner, .target = owner.name + "_example_" + *example};
}

} // namespace brace
