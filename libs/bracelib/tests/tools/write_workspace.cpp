// Writes the workspace `brace new <name> --<kind>` would create into an empty or missing folder,
// without git. Used by list_presets_check.cmake to run CMake on freshly rendered templates, and by
// hand to build generated workspaces with plain cmake.
// Usage: bracelib_write_workspace <folder> <name> <app|static|shared> [std=17|20|23]
//            [<member>:<app|static|shared>[:<dep>,<dep>...]]...
// Each extra member is added the way `brace add` adds it: files under apps/ or libs/, the path
// appended to `members` in brace.toml and to the marker block in the root CMakeLists.txt.

#include "bracelib/cmake_edit.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/member.hpp"
#include "bracelib/names.hpp"
#include "bracelib/toml_edit.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t min_argument_count = 4;
constexpr std::string_view std_prefix = "std=";

void write_file(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    if (std::filesystem::exists(path)) {
        throw brace::Error(brace::utf8_from_path(path) + " already exists");
    }
    std::ofstream out(path, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) {
        throw brace::Error("could not write " + brace::utf8_from_path(path));
    }
}

std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(separator, start), text.size());
        parts.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

brace::Member make_member(const std::string& name, std::string_view kind_name,
                          std::vector<std::string> deps) {
    brace::validate_name(name, "member name");
    const brace::MemberKind kind = brace::parse_kind(kind_name, {"command line", 0});
    const std::string parent = brace::is_library(kind) ? "libs" : "apps";
    return brace::Member{
        .name = name, .kind = kind, .path = parent + "/" + name, .deps = std::move(deps)};
}

// "name:kind" or "name:kind:dep1,dep2".
brace::Member parse_extra_member(std::string_view text) {
    const std::vector<std::string> parts = split(text, ':');
    if (parts.size() < 2 || parts.size() > 3) {
        throw brace::Error("expected <member>:<kind>[:<deps>], got " + std::string(text));
    }
    std::vector<std::string> deps;
    if (parts.size() == 3 && !parts[2].empty()) {
        deps = split(parts[2], ',');
    }
    return make_member(parts[0], parts[1], std::move(deps));
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void overwrite_file(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void write_workspace(const std::filesystem::path& root, std::span<char*> args) {
    const std::string name = args[2];
    brace::validate_name(name, "workspace name");
    const brace::Member first = make_member(name, args[3], {});
    brace::WorkspaceSpec spec{.name = name};
    std::vector<brace::Member> extras;
    for (const std::string_view arg : args.subspan(min_argument_count)) {
        if (arg.starts_with(std_prefix)) {
            spec.cxx_std = std::stoi(std::string(arg.substr(std_prefix.size())));
        } else {
            extras.push_back(parse_extra_member(arg));
        }
    }

    for (const brace::GeneratedFile& file : brace::generate_workspace(spec, first)) {
        write_file(root / file.relative_path, file.content);
    }

    std::vector<std::string> member_paths{first.path.generic_string()};
    std::vector<std::string> library_paths;
    if (brace::is_library(first.kind)) {
        library_paths.push_back(first.path.generic_string());
    }
    for (const brace::Member& member : extras) {
        for (const brace::GeneratedFile& file : brace::generate_member(name, member)) {
            write_file(root / file.relative_path, file.content);
        }
        const std::string path = member.path.generic_string();
        const std::filesystem::path cmake = root / "CMakeLists.txt";
        overwrite_file(cmake, brace::add_member_to_block(
                                  read_file(cmake),
                                  {.path = path, .is_library = brace::is_library(member.kind)},
                                  library_paths));
        if (brace::is_library(member.kind)) {
            library_paths.push_back(path);
        }
        member_paths.push_back(path);
        const std::filesystem::path manifest = root / "brace.toml";
        overwrite_file(manifest,
                       brace::replace_members_array(read_file(manifest), member_paths, manifest));
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));
    if (args.size() < min_argument_count) {
        std::cerr << "usage: bracelib_write_workspace <folder> <name> <app|static|shared> "
                     "[std=N] [<member>:<kind>[:<deps>]]...\n";
        return 2;
    }
    try {
        write_workspace(brace::path_from_utf8(args[1]), args);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
