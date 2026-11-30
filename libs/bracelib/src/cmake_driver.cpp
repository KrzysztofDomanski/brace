#include "bracelib/cmake_driver.hpp"

#include "bracelib/capped_read.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/presets.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view cmake_program = "cmake";
constexpr std::string_view ctest_program = "ctest";
constexpr std::string_view cmake_install_hint = "install CMake 3.25 or newer and add it to PATH";
constexpr std::string_view cache_file_name = "CMakeCache.txt";
// Real caches are well under 1 MiB; the cap stops a planted device or huge file from making brace
// read without end.
constexpr std::size_t max_cache_bytes = std::size_t{16} * 1024 * 1024;
constexpr std::string_view runtime_folder = "bin";
constexpr std::string_view windows_executable_suffix = ".exe";
constexpr std::string_view ninja_build_file = "build.ninja";
constexpr std::string_view makefile = "Makefile";
constexpr std::array<std::string_view, 2> solution_extensions{".sln", ".slnx"};
constexpr std::string_view xcode_project_extension = ".xcodeproj";
constexpr std::size_t max_quoted_value_length = 64;
constexpr std::string_view generators_heading = "Generators";
constexpr std::string_view default_generator_marker = "* ";
constexpr std::string_view total_tests_label = "Total Tests:";
// ctest options that narrow the tests it runs. The first list takes a value, either as the next
// argument or joined with `=` (`--tests-regex=Greet`).
constexpr std::array<std::string_view, 12> selecting_options{
    "-C", "--build-config", "-L", "--label-regex",   "-LE", "--label-exclude",
    "-R", "--tests-regex",  "-E", "--exclude-regex", "-I",  "--tests-information"};
constexpr std::array<std::string_view, 2> selecting_flags{"-U", "--union"};
constexpr std::string_view windows_fallback_generator = "Visual Studio 17 2022";
constexpr std::string_view posix_fallback_generator = "Unix Makefiles";

std::string_view trimmed(std::string_view text) noexcept {
    constexpr std::string_view blanks = " \t\r";
    const std::size_t first = text.find_first_not_of(blanks);
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(blanks);
    return text.substr(first, last - first + 1);
}

// The lines of `text`, without their line ends.
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        lines.push_back(text.substr(0, end));
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return lines;
}

// `KEY:TYPE=value` or `KEY=value`; nothing for comments and other keys.
std::optional<std::string> cache_entry_value(std::string_view line, std::string_view key) {
    if (!line.starts_with(key) || line.size() == key.size()) {
        return std::nullopt;
    }
    const char after_key = line.at(key.size());
    if (after_key != ':' && after_key != '=') {
        return std::nullopt;
    }
    const std::size_t equals = line.find('=', key.size());
    if (equals == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view value = line.substr(equals + 1);
    if (value.ends_with('\r')) {
        value.remove_suffix(1);
    }
    return std::string(value);
}

bool is_plain_file(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
}

// The preset whose cache this is, when it sits at build/<preset>/CMakeCache.txt as brace's own
// caches do; nothing for a cache anywhere else.
std::optional<std::string> cache_preset(const std::filesystem::path& cache) {
    const std::filesystem::path folder = cache.parent_path();
    if (folder.parent_path().filename() != path_from_utf8(build_folder_name)) {
        return std::nullopt;
    }
    std::string preset = utf8_from_path(folder.filename());
    if (!is_preset_name(preset)) {
        return std::nullopt;
    }
    return preset;
}

// build/<preset>/CMakeCache.txt, which reads the same from the workspace root, or the path as
// given when the cache is not in a preset folder.
std::string shown_cache(const std::filesystem::path& cache) {
    const std::optional<std::string> preset = cache_preset(cache);
    if (!preset) {
        return generic_utf8_from_path(cache);
    }
    return std::string(build_folder_name) + "/" + *preset + "/" + std::string(cache_file_name);
}

std::string clean_and_rebuild_hint(const std::filesystem::path& cache) {
    const std::optional<std::string> preset = cache_preset(cache);
    if (!preset) {
        return "; delete the folder that holds it and build again";
    }
    return "; delete the folder with `brace clean --profile " + *preset + "` and build again";
}

// The text of a CMakeCache.txt, or nothing when there is none. A link or a file over the cap is
// refused rather than read: the cache decides which folder brace runs programs from.
std::optional<std::string> cache_text(const std::filesystem::path& cache) {
    std::error_code error;
    const std::filesystem::file_type type = std::filesystem::symlink_status(cache, error).type();
    if (type == std::filesystem::file_type::not_found) {
        return std::nullopt;
    }
    if (type != std::filesystem::file_type::regular) {
        throw Error(shown_cache(cache) + " is a link or not a regular file" +
                    clean_and_rebuild_hint(cache));
    }
    std::optional<std::string> text = read_capped(cache, max_cache_bytes);
    if (!text) {
        throw Error(shown_cache(cache) + " is larger than 16 MiB" + clean_and_rebuild_hint(cache));
    }
    return text;
}

bool has_entry_with_extension(const std::filesystem::path& folder, std::string_view extension) {
    const std::filesystem::path wanted = path_from_utf8(extension);
    std::error_code error;
    std::filesystem::directory_iterator entry(folder, error);
    const std::filesystem::directory_iterator end;
    while (!error && entry != end) {
        if (entry->path().extension() == wanted) {
            return true;
        }
        entry.increment(error);
    }
    return false;
}

// Whether `generator` has written its build system into `build_dir`. CMake writes the cache
// before it generates anything, so after a failed configure only the cache is there.
bool has_build_system(const std::filesystem::path& build_dir, std::string_view generator) {
    if (generator.starts_with("Ninja")) {
        return is_plain_file(build_dir / ninja_build_file);
    }
    if (generator.ends_with("Makefiles")) {
        return is_plain_file(build_dir / makefile);
    }
    if (generator.starts_with("Visual Studio")) {
        return std::ranges::any_of(solution_extensions, [&](std::string_view extension) {
            return has_entry_with_extension(build_dir, extension);
        });
    }
    if (generator == "Xcode") {
        return has_entry_with_extension(build_dir, xcode_project_extension);
    }
    // brace does not know what other generators write, so for them the cache has to be enough.
    return true;
}

bool is_configured(const std::filesystem::path& build_dir) {
    const std::filesystem::path cache = build_dir / cache_file_name;
    if (!is_plain_file(cache)) {
        return false;
    }
    const std::optional<std::string> generator = read_cache_value(cache, "CMAKE_GENERATOR");
    return generator && has_build_system(build_dir, *generator);
}

std::string executable_file_name(std::string_view target, const HostInfo& host) {
    std::string name(target);
    if (host.os == HostOs::windows) {
        name += windows_executable_suffix;
    }
    return name;
}

GeneratorOverride choose_generator(Context& ctx) {
    if (ctx.tools().find("ninja")) {
        return {};
    }
    const Command help = make_command(std::string(cmake_program), {"--help"});
    ctx.console().command(help);
    const CapturedOutput output = ctx.runner().capture(help);
    std::optional<std::string> generator;
    if (output.exit_code == 0) {
        generator = default_generator_from_help(output.output);
    }
    // CMAKE_GENERATOR=Ninja makes cmake --help star Ninja, which is the generator that is missing.
    if (generator && generator->starts_with("Ninja")) {
        generator.reset();
    }
    return {.generator = generator.value_or(fallback_generator(ctx.host()))};
}

// The ctest command for `selection`, with -C added for a multi-config build folder.
Command ctest_for_build(const Context& ctx, const Workspace& workspace, std::string_view preset,
                        const TestSelection& selection) {
    (void)require_tool(ctx.tools(), ctest_program, cmake_install_hint);
    TestSelection chosen = selection;
    if (!chosen.configuration) {
        chosen.configuration = multi_config_configuration(preset_build_dir(workspace, preset));
    }
    return ctest_command(workspace, preset, chosen);
}

bool is_selecting_option_with_value(std::string_view argument) {
    return std::ranges::any_of(selecting_options, [argument](std::string_view option) {
        return argument.starts_with(option) && argument.substr(option.size()).starts_with('=');
    });
}

// The arguments in `extra` that choose which tests run, each with its value. ctest writes the
// files that options such as --output-junit and --output-log name even under -N, so a listing
// that repeated them would replace the real run's report with an empty one.
std::vector<std::string> selecting_arguments(const std::vector<std::string>& extra) {
    std::vector<std::string> kept;
    for (auto argument = extra.begin(); argument != extra.end(); ++argument) {
        if (std::ranges::find(selecting_flags, *argument) != selecting_flags.end() ||
            is_selecting_option_with_value(*argument)) {
            kept.push_back(*argument);
        } else if (std::ranges::find(selecting_options, *argument) != selecting_options.end() &&
                   std::next(argument) != extra.end()) {
            kept.push_back(*argument);
            kept.push_back(*++argument);
        }
    }
    return kept;
}

// N from the "Total Tests: N" line that `ctest -N` ends with.
std::optional<int> total_tests(std::string_view output) {
    const std::size_t label = output.rfind(total_tests_label);
    if (label == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view rest = output.substr(label + total_tests_label.size());
    rest.remove_prefix(std::min(rest.find_first_not_of(' '), rest.size()));
    int count = 0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), count);
    if (error != std::errc() || end == rest.data()) {
        return std::nullopt;
    }
    return count;
}

} // namespace

std::optional<std::string> default_generator_from_help(std::string_view cmake_help) {
    bool in_generators = false;
    for (const std::string_view line : lines_of(cmake_help)) {
        if (trimmed(line) == generators_heading) {
            in_generators = true;
            continue;
        }
        if (!in_generators || !line.starts_with(default_generator_marker)) {
            continue;
        }
        std::string_view name = line.substr(default_generator_marker.size());
        name = trimmed(name.substr(0, name.find('=')));
        if (!name.empty()) {
            return std::string(name);
        }
    }
    return std::nullopt;
}

std::string fallback_generator(const HostInfo& host) {
    return std::string(host.os == HostOs::windows ? windows_fallback_generator
                                                  : posix_fallback_generator);
}

Command configure_command(const Workspace& workspace, std::string_view preset,
                          const GeneratorOverride& generator) {
    Command command =
        make_command(std::string(cmake_program), {"--preset", std::string(preset)}, workspace.root);
    if (generator.generator) {
        command.args.emplace_back("-G");
        command.args.push_back(*generator.generator);
    }
    return command;
}

Command build_command(const Workspace& workspace, std::string_view preset,
                      const BuildOptions& options) {
    Command command = make_command(std::string(cmake_program),
                                   {"--build", "--preset", std::string(preset)}, workspace.root);
    if (options.configuration) {
        command.args.emplace_back("--config");
        command.args.push_back(*options.configuration);
    }
    if (!options.targets.empty()) {
        command.args.emplace_back("--target");
        command.args.insert(command.args.end(), options.targets.begin(), options.targets.end());
    }
    if (options.jobs) {
        command.args.emplace_back("-j");
        command.args.push_back(std::to_string(*options.jobs));
    }
    if (options.verbose) {
        command.args.emplace_back("-v");
    }
    return command;
}

Command ctest_command(const Workspace& workspace, std::string_view preset,
                      const TestSelection& selection) {
    Command command =
        make_command(std::string(ctest_program), {"--preset", std::string(preset)}, workspace.root);
    command.env = selection.env;
    if (selection.configuration) {
        command.args.emplace_back("-C");
        command.args.push_back(*selection.configuration);
    }
    if (selection.member) {
        // Member names are letters, digits, `_` and `-`, so the anchored label needs no escaping.
        command.args.emplace_back("-L");
        command.args.push_back("^" + *selection.member + "$");
    }
    if (selection.filter) {
        command.args.emplace_back("-R");
        command.args.push_back(*selection.filter);
    }
    command.args.insert(command.args.end(), selection.extra.begin(), selection.extra.end());
    return command;
}

std::vector<std::string> member_build_targets(const Member& member) {
    return member_targets(member);
}

std::optional<std::string> read_cache_value(const std::filesystem::path& cache,
                                            std::string_view key) {
    const std::optional<std::string> text = cache_text(cache);
    if (!text) {
        return std::nullopt;
    }
    for (const std::string_view line : lines_of(*text)) {
        if (std::optional<std::string> value = cache_entry_value(line, key)) {
            return value;
        }
    }
    return std::nullopt;
}

std::optional<std::string> multi_config_configuration(const std::filesystem::path& build_dir) {
    const std::filesystem::path cache = build_dir / cache_file_name;
    if (!read_cache_value(cache, "CMAKE_CONFIGURATION_TYPES")) {
        return std::nullopt;
    }
    std::optional<std::string> build_type = read_cache_value(cache, "CMAKE_BUILD_TYPE");
    if (!build_type || build_type->empty()) {
        return std::nullopt;
    }
    // The configuration becomes a folder under bin/, so it gets the same plain-name check as a
    // preset: an absolute path or `..` would point `brace run` at a program outside the build.
    if (!is_preset_name(*build_type)) {
        throw Error(shown_cache(cache) + " sets CMAKE_BUILD_TYPE to " +
                    quoted_excerpt(*build_type, max_quoted_value_length) +
                    ", which is not a configuration name such as `Debug`" +
                    clean_and_rebuild_hint(cache));
    }
    return build_type;
}

int ensure_configured(Context& ctx, const Workspace& workspace, std::string_view preset) {
    if (is_configured(preset_build_dir(workspace, preset))) {
        return 0;
    }
    (void)require_tool(ctx.tools(), cmake_program, cmake_install_hint);
    const GeneratorOverride generator = choose_generator(ctx);
    if (generator.generator) {
        const std::string how =
            ctx.dry_run() ? " would be configured with the `" + *generator.generator +
                                "` generator (a guess: a dry run does not ask cmake for its "
                                "default)"
                          : " is configured with the `" + *generator.generator + "` generator";
        ctx.console().warning("ninja not found, so build/" + std::string(preset) + how +
                              "; installing Ninja is recommended (then run `brace clean "
                              "--profile " +
                              std::string(preset) + "` to switch to it)");
    }
    const Command configure = configure_command(workspace, preset, generator);
    ctx.console().command(configure);
    return ctx.runner().run(configure);
}

int build_preset(Context& ctx, const Workspace& workspace, std::string_view preset,
                 BuildOptions options) {
    (void)require_tool(ctx.tools(), cmake_program, cmake_install_hint);
    const int configured = ensure_configured(ctx, workspace, preset);
    if (configured != 0) {
        return configured;
    }
    if (!options.configuration) {
        options.configuration = multi_config_configuration(preset_build_dir(workspace, preset));
    }
    const Command build = build_command(workspace, preset, options);
    ctx.console().command(build);
    return ctx.runner().run(build);
}

int run_tests(Context& ctx, const Workspace& workspace, std::string_view preset,
              const TestSelection& selection) {
    const Command ctest = ctest_for_build(ctx, workspace, preset, selection);
    ctx.console().command(ctest);
    return ctx.runner().run(ctest);
}

std::optional<int> count_selected_tests(Context& ctx, const Workspace& workspace,
                                        std::string_view preset, const TestSelection& selection) {
    TestSelection listed_selection = selection;
    listed_selection.extra = selecting_arguments(selection.extra);
    Command listing = ctest_for_build(ctx, workspace, preset, listed_selection);
    listing.args.emplace_back("-N");
    ctx.console().command(listing);
    const CapturedOutput listed = ctx.runner().capture(listing);
    if (listed.exit_code != 0) {
        return std::nullopt;
    }
    return total_tests(listed.output);
}

std::optional<std::filesystem::path> find_built_executable(const std::filesystem::path& build_dir,
                                                           std::string_view target,
                                                           std::string_view configuration) {
    const std::filesystem::path bin = build_dir / runtime_folder;
    std::vector<std::filesystem::path> folders{bin};
    if (!configuration.empty()) {
        folders.push_back(bin / path_from_utf8(configuration));
    }
    for (const std::filesystem::path& folder : folders) {
        const std::filesystem::path plain = folder / path_from_utf8(target);
        std::filesystem::path with_suffix = plain;
        with_suffix += path_from_utf8(windows_executable_suffix);
        for (const std::filesystem::path& candidate : {plain, with_suffix}) {
            if (is_plain_file(candidate)) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

std::filesystem::path built_executable(const Context& ctx, const Workspace& workspace,
                                       std::string_view preset, std::string_view target) {
    const std::filesystem::path build_dir = preset_build_dir(workspace, preset);
    const std::optional<std::filesystem::path> built = find_built_executable(
        build_dir, target, multi_config_configuration(build_dir).value_or(""));
    if (built) {
        return *built;
    }
    if (ctx.dry_run()) {
        return build_dir / runtime_folder /
               path_from_utf8(executable_file_name(target, ctx.host()));
    }
    const std::filesystem::path bin =
        (build_dir / runtime_folder).lexically_relative(workspace.root);
    throw Error("built `" + std::string(target) + "` but found no executable for it in " +
                generic_utf8_from_path(bin) + "; check that the target is an executable");
}

} // namespace brace
