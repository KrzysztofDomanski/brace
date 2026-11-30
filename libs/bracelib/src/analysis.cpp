#include "bracelib/analysis.hpp"

#include "bracelib/capped_read.hpp"
#include "bracelib/cmake_driver.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/member.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view stop_with_stack_trace = "halt_on_error=1:print_stacktrace=1";
constexpr std::string_view detect_leaks = ":detect_leaks=1";

constexpr std::array all_checks{CheckKind::asan, CheckKind::tsan, CheckKind::valgrind};
constexpr std::size_t max_quoted_length = 64;

constexpr std::array<std::string_view, 3> valgrind_options{
    "--error-exitcode=1", "--leak-check=full", "--errors-for-leak-kinds=definite"};

constexpr std::string_view compiler_file_name = "CMakeCXXCompiler.cmake";
// CMakeCXXCompiler.cmake is a few KiB; the cap only stops a planted device or huge file.
constexpr std::size_t max_compiler_file_bytes = std::size_t{1024} * 1024;
constexpr std::string_view profdata_file = "coverage.profdata";
// Paths under a tests/ folder or FetchContent's _deps/ are not the code being measured.
constexpr std::string_view llvm_ignored_files = R"([/\\](_deps|tests)[/\\])";

constexpr std::string_view runtime_folder = "bin";
constexpr std::string_view library_folder = "lib";

constexpr std::chrono::milliseconds::rep milliseconds_per_tenth = 100;
constexpr std::chrono::milliseconds::rep tenths_per_second = 10;

bool is_ascii_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool is_version_character(char c) noexcept {
    return is_ascii_digit(c) || c == '.';
}

std::string join_options() {
    std::string joined;
    for (const std::string_view option : valgrind_options) {
        if (!joined.empty()) {
            joined += ' ';
        }
        joined += option;
    }
    return joined;
}

CheckKind check_kind_from(std::string_view name) {
    const auto found = std::ranges::find(all_checks, name, check_name);
    if (found == all_checks.end()) {
        throw UsageError("unknown check " + quoted_excerpt(name, max_quoted_length) +
                         " in --only; use asan, tsan or valgrind");
    }
    return *found;
}

// The first clause of a preset's unavailable reason, without the advice after `; `, which is
// about choosing another preset and does not fit a table cell.
std::string first_clause(std::string_view reason) {
    return std::string(reason.substr(0, reason.find("; ")));
}

std::optional<std::string> skip_reason(CheckKind kind, const HostInfo& host,
                                       const ToolFinder& tools) {
    switch (kind) {
    case CheckKind::asan:
        return std::nullopt;
    case CheckKind::tsan:
        if (const std::optional<std::string> reason = preset_unavailable_reason("tsan", host)) {
            return first_clause(*reason);
        }
        return std::nullopt;
    case CheckKind::valgrind:
        if (!tools.find("valgrind")) {
            return "valgrind not found; " + std::string(valgrind_install_hint);
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::string status_text(const CheckResult& result) {
    switch (result.status) {
    case StepStatus::passed:
        return "passed";
    case StepStatus::failed:
        return result.detail.empty() ? "failed" : "failed (" + result.detail + ")";
    case StepStatus::skipped:
        return "skipped: " + result.detail;
    case StepStatus::planned:
        return "would run";
    }
    return "failed";
}

bool has_run(StepStatus status) noexcept {
    return status == StepStatus::passed || status == StepStatus::failed;
}

// Seconds with one decimal, rounded to the nearest tenth: "12.3s".
std::string seconds_text(std::chrono::milliseconds elapsed) {
    const std::chrono::milliseconds::rep tenths =
        (elapsed.count() + (milliseconds_per_tenth / 2)) / milliseconds_per_tenth;
    return std::to_string(tenths / tenths_per_second) + "." +
           std::to_string(tenths % tenths_per_second) + "s";
}

// The text of a file CMake wrote into the build folder, or nothing when it is missing. A link or
// an oversized file is refused, as for CMakeCache.txt.
std::optional<std::string> generated_cmake_file(const std::filesystem::path& file,
                                                const std::filesystem::path& build_dir) {
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::symlink_status(file, error).type();
    if (type == std::filesystem::file_type::not_found) {
        return std::nullopt;
    }
    const std::string shown = generic_utf8_from_path(file.lexically_relative(build_dir));
    if (type != std::filesystem::file_type::regular) {
        throw Error(shown + " in the build folder is a link or not a regular file; delete the "
                            "build folder and build again");
    }
    std::optional<std::string> text = read_capped(file, max_compiler_file_bytes);
    if (!text) {
        throw Error(shown + " in the build folder is larger than 1 MiB; delete the build folder "
                            "and build again");
    }
    return text;
}

// The numeric CMake version that configured the folder, such as `3.31.0`, from the cache.
std::optional<std::string> cmake_cache_version(const std::filesystem::path& build_dir) {
    const std::filesystem::path cache = build_dir / "CMakeCache.txt";
    const std::optional<std::string> major = read_cache_value(cache, "CMAKE_CACHE_MAJOR_VERSION");
    const std::optional<std::string> minor = read_cache_value(cache, "CMAKE_CACHE_MINOR_VERSION");
    const std::optional<std::string> patch = read_cache_value(cache, "CMAKE_CACHE_PATCH_VERSION");
    if (!major || !minor || !patch) {
        return std::nullopt;
    }
    std::string version = *major + "." + *minor + "." + *patch;
    if (!std::ranges::all_of(version, is_version_character)) {
        return std::nullopt;
    }
    return version;
}

// True for `3.31.0` and `3.31.0-rc1` when the version is 3.31.0, false for `3.31.01`.
bool names_version(std::string_view folder_name, std::string_view version) {
    if (!folder_name.starts_with(version)) {
        return false;
    }
    return folder_name.size() == version.size() || !is_ascii_digit(folder_name.at(version.size()));
}

bool is_real_folder(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::symlink_status(path, error).type() ==
           std::filesystem::file_type::directory;
}

// The CMakeFiles/<version> folder CMake wrote when it identified the compiler. CMake names it
// after its full version, such as `3.31.0-rc1` or `3.30.20240601-g1234567`, but the cache holds
// only the numbers, so the folder is found by listing. An exact match wins; otherwise the greatest
// name, since an upgrade leaves the older folder behind. Links are passed over.
std::optional<std::filesystem::path> cmake_version_folder(const std::filesystem::path& build_dir) {
    const std::optional<std::string> version = cmake_cache_version(build_dir);
    if (!version) {
        return std::nullopt;
    }
    std::optional<std::filesystem::path> chosen;
    std::string chosen_name;
    std::error_code error;
    std::filesystem::directory_iterator iterator(build_dir / "CMakeFiles", error);
    const std::filesystem::directory_iterator end;
    for (; !error && iterator != end; iterator.increment(error)) {
        const std::filesystem::path& folder = iterator->path();
        const std::string name = utf8_from_path(folder.filename());
        if (!names_version(name, *version) || !is_real_folder(folder)) {
            continue;
        }
        const bool better =
            !chosen || (chosen_name != *version && (name == *version || name > chosen_name));
        if (better) {
            chosen = folder;
            chosen_name = name;
        }
    }
    return chosen;
}

// The version after `word` in a compiler's file name: `-18` in `clang++-18`, `-13` in
// `x86_64-linux-gnu-g++-13`. Empty when the name has none.
std::string version_suffix(const std::filesystem::path& compiler, std::string_view word) {
    const std::string name = utf8_from_path(compiler.filename());
    const std::size_t found = name.rfind(word);
    if (found == std::string::npos) {
        return {};
    }
    const std::string_view rest = std::string_view(name).substr(found + word.size());
    if (rest.size() < 2 || rest.front() != '-' ||
        !std::ranges::all_of(rest.substr(1), is_version_character)) {
        return {};
    }
    return std::string(rest);
}

// The compiler as CMake recorded it, then with links resolved. Debian's /usr/bin/clang++ leads to
// /usr/lib/llvm-18/bin/clang++, next to llvm-cov, and /usr/bin/g++ to a versioned g++-13.
std::vector<std::filesystem::path> compiler_paths(const std::filesystem::path& compiler) {
    std::vector<std::filesystem::path> paths{compiler};
    if (compiler.is_absolute()) {
        std::error_code error;
        std::filesystem::path resolved = std::filesystem::weakly_canonical(compiler, error);
        if (!error && resolved != compiler) {
            paths.push_back(std::move(resolved));
        }
    }
    return paths;
}

// The first version suffix that any of `words` has in any of the compiler's paths.
std::string compiler_version_suffix(const std::vector<std::filesystem::path>& paths,
                                    std::initializer_list<std::string_view> words) {
    for (const std::filesystem::path& path : paths) {
        for (const std::string_view word : words) {
            std::string suffix = version_suffix(path, word);
            if (!suffix.empty()) {
                return suffix;
            }
        }
    }
    return {};
}

std::optional<std::filesystem::path>
find_llvm_tool(std::string_view name, const CompilerInfo& compiler, const ToolFinder& tools) {
    const std::vector<std::filesystem::path> paths = compiler_paths(compiler.path);
    std::vector<std::string> candidates;
    for (const std::filesystem::path& path : paths) {
        if (path.is_absolute()) {
            candidates.push_back(utf8_from_path(path.parent_path() / path_from_utf8(name)));
        }
    }
    const std::string suffix = compiler_version_suffix(paths, {"clang++", "clang"});
    if (!suffix.empty()) {
        candidates.push_back(std::string(name) + suffix);
    }
    candidates.emplace_back(name);
    for (const std::string& candidate : candidates) {
        if (std::optional<std::filesystem::path> found = tools.find(candidate)) {
            return found;
        }
    }
    return std::nullopt;
}

// gcov reads only the .gcda files of its own GCC version, so g++-13 needs gcov-13 where the plain
// gcov belongs to another GCC. Empty when the compiler has no version suffix or no such gcov is
// on PATH; gcovr then runs the plain gcov.
std::filesystem::path find_matching_gcov(const CompilerInfo& compiler, const ToolFinder& tools) {
    const std::string suffix = compiler_version_suffix(compiler_paths(compiler.path), {"g++"});
    if (suffix.empty()) {
        return {};
    }
    return tools.find("gcov" + suffix).value_or(std::filesystem::path());
}

bool is_plain_word_character(char c) noexcept {
    const bool alphanumeric = is_ascii_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    return alphanumeric || std::string_view("/._+-").find(c) != std::string_view::npos;
}

// gcovr splits --gcov-executable into words as a POSIX shell would, so a path with any other
// character is single-quoted for that split.
std::string gcovr_word(const std::string& text) {
    if (!text.empty() && std::ranges::all_of(text, is_plain_word_character)) {
        return text;
    }
    std::string quoted = "'";
    for (const char c : text) {
        if (c == '\'') {
            quoted += R"('"'"')";
        } else {
            quoted += c;
        }
    }
    return quoted + "'";
}

bool is_clang(std::string_view compiler_id) noexcept {
    return compiler_id == "Clang" || compiler_id == "AppleClang";
}

// A literal path inside a regular expression.
std::string regex_escaped(std::string_view text) {
    constexpr std::string_view special = R"(\^$.|?*+()[]{})";
    std::string escaped;
    for (const char c : text) {
        if (special.find(c) != std::string_view::npos) {
            escaped += '\\';
        }
        escaped += c;
    }
    return escaped;
}

Command gcovr_command(const Workspace& workspace, const CoverageTools& tools,
                      const std::filesystem::path& build_dir) {
    Command command{.program = utf8_from_path(tools.report),
                    .args = {"--root", utf8_from_path(workspace.root)},
                    .working_dir = workspace.root,
                    .env = {}};
    if (!tools.gcov.empty()) {
        command.args.emplace_back("--gcov-executable");
        command.args.push_back(gcovr_word(utf8_from_path(tools.gcov)));
    }
    // Relative filters are matched against paths relative to the root (the working folder).
    for (const Member& member : workspace.members) {
        command.args.emplace_back("--filter");
        command.args.push_back(regex_escaped(generic_utf8_from_path(member.path)) + "/");
    }
    const std::vector<std::string> rest{"--exclude",
                                        ".*/tests/.*",
                                        "--print-summary",
                                        "--html-details",
                                        utf8_from_path(coverage_report_index(build_dir)),
                                        utf8_from_path(build_dir)};
    command.args.insert(command.args.end(), rest.begin(), rest.end());
    return command;
}

// Every member's test program, and the shared libraries whose code lives outside them.
std::vector<std::string> coverage_objects(const Workspace& workspace,
                                          const std::filesystem::path& build_dir,
                                          const HostInfo& host) {
    const std::string library_suffix = host.os == HostOs::macos ? ".dylib" : ".so";
    std::vector<std::string> objects;
    objects.reserve(workspace.members.size() * 2);
    for (const Member& member : workspace.members) {
        objects.push_back(
            utf8_from_path(build_dir / runtime_folder / path_from_utf8(member.name + "_tests")));
    }
    for (const Member& member : workspace.members) {
        if (member.kind == MemberKind::shared_library) {
            objects.push_back(utf8_from_path(build_dir / library_folder /
                                             path_from_utf8("lib" + member.name + library_suffix)));
        }
    }
    return objects;
}

std::vector<Command> llvm_commands(const Workspace& workspace, const CoverageTools& tools,
                                   const std::filesystem::path& build_dir, const HostInfo& host) {
    const std::filesystem::path profdata = build_dir / profdata_file;
    const Command merge{.program = utf8_from_path(tools.merge),
                        .args = {"merge", "-sparse",
                                 utf8_from_path(coverage_profiles_dir(build_dir)), "-o",
                                 utf8_from_path(profdata)},
                        .working_dir = workspace.root,
                        .env = {}};
    std::vector<std::string> inputs;
    const std::vector<std::string> objects = coverage_objects(workspace, build_dir, host);
    for (std::size_t index = 0; index < objects.size(); ++index) {
        if (index > 0) {
            inputs.emplace_back("-object");
        }
        inputs.push_back(objects.at(index));
    }
    inputs.push_back("-instr-profile=" + utf8_from_path(profdata));
    inputs.push_back("-ignore-filename-regex=" + std::string(llvm_ignored_files));

    Command report{.program = utf8_from_path(tools.report),
                   .args = {"report"},
                   .working_dir = workspace.root,
                   .env = {}};
    report.args.insert(report.args.end(), inputs.begin(), inputs.end());
    Command show{.program = utf8_from_path(tools.report),
                 .args = {"show"},
                 .working_dir = workspace.root,
                 .env = {}};
    show.args.insert(show.args.end(), inputs.begin(), inputs.end());
    show.args.emplace_back("-format=html");
    show.args.push_back("-output-dir=" +
                        utf8_from_path(build_dir / path_from_utf8(coverage_report_folder)));
    return {merge, report, show};
}

} // namespace

std::vector<std::pair<std::string, std::string>> sanitizer_env(const Environment& env,
                                                               const HostInfo& host) {
    std::vector<std::pair<std::string, std::string>> variables;
    if (!env.get("ASAN_OPTIONS")) {
        std::string options(stop_with_stack_trace);
        // LeakSanitizer ships with ASan only on Linux; elsewhere the option aborts the run.
        if (host.os == HostOs::linux) {
            options += detect_leaks;
        }
        variables.emplace_back("ASAN_OPTIONS", std::move(options));
    }
    if (!env.get("UBSAN_OPTIONS")) {
        variables.emplace_back("UBSAN_OPTIONS", std::string(stop_with_stack_trace));
    }
    return variables;
}

std::string_view check_name(CheckKind kind) noexcept {
    switch (kind) {
    case CheckKind::asan:
        return "asan";
    case CheckKind::tsan:
        return "tsan";
    case CheckKind::valgrind:
        return "valgrind";
    }
    return "asan";
}

std::vector<std::string> split_check_list(std::string_view list) {
    std::vector<std::string> names;
    std::string_view rest = list;
    while (true) {
        const std::size_t comma = rest.find(',');
        const std::string_view item = rest.substr(0, comma);
        if (item.empty()) {
            throw UsageError("--only " + quoted_excerpt(list, max_quoted_length) +
                             " has an empty item; separate the checks with single commas, as "
                             "in `asan,valgrind`");
        }
        names.emplace_back(item);
        if (comma == std::string_view::npos) {
            return names;
        }
        rest.remove_prefix(comma + 1);
    }
}

std::vector<CheckStep> plan_check(const HostInfo& host, const ToolFinder& tools,
                                  const std::vector<std::string>& only) {
    std::vector<CheckKind> chosen;
    chosen.reserve(only.size());
    for (const std::string& name : only) {
        chosen.push_back(check_kind_from(name));
    }
    std::vector<CheckStep> steps;
    for (const CheckKind kind : all_checks) {
        if (only.empty() || std::ranges::find(chosen, kind) != chosen.end()) {
            steps.push_back({.kind = kind, .skip_reason = skip_reason(kind, host, tools)});
        }
    }
    return steps;
}

std::vector<std::vector<std::string>> check_table(const std::vector<CheckResult>& results) {
    std::vector<std::vector<std::string>> rows{{"check", "status", "time"}};
    for (const CheckResult& result : results) {
        rows.push_back({std::string(check_name(result.kind)), status_text(result),
                        has_run(result.status) ? seconds_text(result.elapsed) : "-"});
    }
    return rows;
}

std::vector<std::string> memcheck_arguments(const std::filesystem::path& valgrind) {
    return {"-T",          "memcheck",
            "--overwrite", "MemoryCheckCommand=" + utf8_from_path(valgrind),
            "--overwrite", "MemoryCheckCommandOptions=" + join_options()};
}

Command valgrind_app_command(const std::filesystem::path& valgrind,
                             const std::filesystem::path& executable,
                             const std::vector<std::string>& args) {
    Command command{.program = utf8_from_path(valgrind),
                    .args =
                        std::vector<std::string>(valgrind_options.begin(), valgrind_options.end()),
                    .working_dir = {},
                    .env = {}};
    command.args.push_back(utf8_from_path(executable));
    command.args.insert(command.args.end(), args.begin(), args.end());
    return command;
}

std::optional<std::string> cmake_set_value(std::string_view text, std::string_view variable) {
    const std::string opening = "set(" + std::string(variable) + " \"";
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string_view line = text.substr(start, end - start);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.starts_with(opening) && line.ends_with("\")")) {
            return std::string(line.substr(opening.size(), line.size() - opening.size() - 2));
        }
        start = end + 1;
    }
    return std::nullopt;
}

std::optional<CompilerInfo> read_cxx_compiler(const std::filesystem::path& build_dir) {
    const std::optional<std::filesystem::path> version_folder = cmake_version_folder(build_dir);
    if (!version_folder) {
        return std::nullopt;
    }
    const std::filesystem::path file = *version_folder / compiler_file_name;
    const std::optional<std::string> text = generated_cmake_file(file, build_dir);
    if (!text) {
        return std::nullopt;
    }
    std::optional<std::string> id = cmake_set_value(*text, "CMAKE_CXX_COMPILER_ID");
    if (!id) {
        return std::nullopt;
    }
    const std::optional<std::string> compiler = cmake_set_value(*text, "CMAKE_CXX_COMPILER");
    return CompilerInfo{.id = std::move(*id),
                        .path = compiler ? path_from_utf8(*compiler) : std::filesystem::path()};
}

CoverageTools choose_coverage_tools(const CompilerInfo& compiler, const ToolFinder& tools) {
    if (compiler.id == "GNU") {
        if (std::optional<std::filesystem::path> gcovr = tools.find("gcovr")) {
            return {.tool = CoverageTool::gcovr,
                    .report = std::move(*gcovr),
                    .merge = {},
                    .gcov = find_matching_gcov(compiler, tools)};
        }
        return {};
    }
    if (is_clang(compiler.id)) {
        std::optional<std::filesystem::path> profdata =
            find_llvm_tool("llvm-profdata", compiler, tools);
        std::optional<std::filesystem::path> cov = find_llvm_tool("llvm-cov", compiler, tools);
        if (profdata && cov) {
            return {.tool = CoverageTool::llvm_cov,
                    .report = std::move(*cov),
                    .merge = std::move(*profdata),
                    .gcov = {}};
        }
    }
    return {};
}

std::string coverage_install_hint(std::string_view compiler_id) {
    if (compiler_id == "GNU") {
        return "install gcovr (`pip install gcovr`)";
    }
    if (is_clang(compiler_id)) {
        return "install llvm-profdata and llvm-cov, which come with LLVM, or add the folder that "
               "holds them to PATH";
    }
    return "configure the coverage preset with GCC and install gcovr, or with Clang and install "
           "llvm-profdata and llvm-cov";
}

std::pair<std::string, std::string> coverage_profile_env(const std::filesystem::path& build_dir) {
    return {"LLVM_PROFILE_FILE",
            utf8_from_path(coverage_profiles_dir(build_dir) / path_from_utf8("%m.profraw"))};
}

std::filesystem::path coverage_profiles_dir(const std::filesystem::path& build_dir) {
    return build_dir / path_from_utf8(coverage_profiles_folder);
}

std::filesystem::path coverage_report_index(const std::filesystem::path& build_dir) {
    return build_dir / path_from_utf8(coverage_report_folder) / "index.html";
}

std::vector<Command> coverage_report_commands(const Workspace& workspace,
                                              const CoverageTools& tools,
                                              const std::filesystem::path& build_dir,
                                              const HostInfo& host) {
    switch (tools.tool) {
    case CoverageTool::gcovr:
        return {gcovr_command(workspace, tools, build_dir)};
    case CoverageTool::llvm_cov:
        return llvm_commands(workspace, tools, build_dir, host);
    case CoverageTool::none:
        break;
    }
    return {};
}

} // namespace brace
