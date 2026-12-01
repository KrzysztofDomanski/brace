#include "brace/cli.hpp"

#include "bracelib/analysis.hpp"
#include "bracelib/context.hpp"
#include "bracelib/dispatch.hpp"
#include "bracelib/environment.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/terminal.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/version.hpp"

#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace::cli {

namespace {

constexpr std::string_view passthrough_separator = "--";
constexpr std::string_view program_name = "brace";
constexpr int default_cxx_std = 20;
constexpr std::string_view empty_option_value =
    "the value is empty; give a value or leave the option out";

// The command line split at the first `--`: what CLI11 parses, and the arguments brace passes on
// untouched to the program `run`, `test` or `valgrind` starts.
struct SplitArguments {
    std::vector<std::string> own;
    std::optional<std::vector<std::string>> passthrough;
};

SplitArguments split_passthrough(const std::vector<std::string>& args) {
    const auto separator = std::ranges::find(args, passthrough_separator);
    if (separator == args.end()) {
        return {.own = args, .passthrough = std::nullopt};
    }
    return {.own = std::vector<std::string>(args.begin(), separator),
            .passthrough = std::vector<std::string>(std::next(separator), args.end())};
}

struct KindFlags {
    bool app = false;
    bool static_library = false;
    bool shared_library = false;
};

[[nodiscard]] MemberKind chosen_kind(const KindFlags& flags) noexcept {
    if (flags.static_library) {
        return MemberKind::static_library;
    }
    if (flags.shared_library) {
        return MemberKind::shared_library;
    }
    return MemberKind::app;
}

// The options `new` and `init` share.
struct WorkspaceFlags {
    KindFlags kind;
    int cxx_std = default_cxx_std;
    std::string test_framework = "gtest";
    std::string vcs = "git";
    bool no_ci = false;
    std::optional<std::string> path;
};

// Where each option writes its value. Only the chosen command's fields are read afterwards.
struct OptionValues {
    GlobalOptions globals;
    std::string new_name;
    WorkspaceFlags new_flags;
    std::optional<std::string> init_name;
    WorkspaceFlags init_flags;
    std::string add_name;
    KindFlags add_kind;
    std::vector<std::string> add_deps;
    std::optional<std::string> add_path;
    BuildRequest build;
    RunRequest run;
    TestRequest test;
    std::optional<std::string> test_sanitize;
    ValgrindRequest valgrind;
    std::vector<std::string> check_only;
    FmtRequest fmt;
    LintRequest lint;
    CleanRequest clean;
};

// A registered subcommand and how to turn its parsed options, plus the arguments after `--` when
// `takes_passthrough` is set, into a request.
struct CommandEntry {
    CLI::App* command = nullptr;
    bool takes_passthrough = false;
    std::function<Request(std::vector<std::string>)> to_request;
};

// A path typed on the command line. Bad UTF-8 or a NUL is the user's input, so the Error from
// path_from_utf8 becomes a UsageError, thrown after the handler ends (see the ASan note in the
// conventions).
std::filesystem::path user_path(const std::string& text, std::string_view option) {
    std::string problem;
    try {
        return path_from_utf8(text);
    } catch (const Error& error) {
        problem = error.what();
    }
    throw UsageError(std::string(option) + ": " + problem);
}

std::optional<std::filesystem::path> optional_user_path(const std::optional<std::string>& text,
                                                        std::string_view option) {
    if (!text) {
        return std::nullopt;
    }
    return user_path(*text, option);
}

struct SanitizerName {
    std::string_view name;
    Sanitizer sanitizer;
};

constexpr std::array sanitizer_names{
    SanitizerName{.name = "address", .sanitizer = Sanitizer::address},
    SanitizerName{.name = "undefined", .sanitizer = Sanitizer::undefined},
    SanitizerName{.name = "thread", .sanitizer = Sanitizer::thread},
    SanitizerName{.name = "memory", .sanitizer = Sanitizer::memory},
};

// CLI11's IsMember check already limits --sanitize to these names; the UsageError only guards
// against the two lists drifting apart.
Sanitizer sanitizer_from(std::string_view name) {
    // An iterator class with MSVC's library and a pointer with libstdc++, so no `auto*`.
    // NOLINTNEXTLINE(readability-qualified-auto)
    const auto found = std::ranges::find(sanitizer_names, name, &SanitizerName::name);
    if (found == sanitizer_names.end()) {
        throw UsageError("unknown sanitizer `" + std::string(name) +
                         "`; use address, undefined, thread or memory");
    }
    return found->sanitizer;
}

[[nodiscard]] Vcs vcs_from(std::string_view name) noexcept {
    return name == "none" ? Vcs::none : Vcs::git;
}

CLI::App* add_command(CLI::App& app, std::string_view name, std::string_view description,
                      std::string_view example) {
    CLI::App* command = app.add_subcommand(std::string(name), std::string(description));
    command->group("COMMANDS");
    command->footer("Example: " + std::string(example));
    // Lets the global -q and --dry-run come after the command name too.
    command->fallthrough();
    return command;
}

void add_kind_flags(CLI::App& command, KindFlags& kind) {
    CLI::Option* app = command.add_flag("--app", kind.app, "An executable (the default)");
    CLI::Option* static_library =
        command.add_flag("--static,--lib", kind.static_library, "A static library");
    CLI::Option* shared_library = command.add_flag(
        "--shared", kind.shared_library, "A shared library with hidden symbols by default");
    app->excludes(static_library)->excludes(shared_library);
    static_library->excludes(shared_library);
}

void add_workspace_flags(CLI::App& command, WorkspaceFlags& flags) {
    add_kind_flags(command, flags.kind);
    command.add_option("--std", flags.cxx_std, "C++ standard: 17, 20 or 23 (default 20)")
        ->check(CLI::IsMember({17, 20, 23}));
    command
        .add_option("--test-framework", flags.test_framework,
                    "Test framework (only gtest is supported)")
        ->check(CLI::IsMember({"gtest"}));
    command.add_option("--vcs", flags.vcs, "Version control: git or none (default git)")
        ->check(CLI::IsMember({"git", "none"}));
    command.add_flag("--no-ci", flags.no_ci, "Leave out .github/workflows/ci.yml");
}

void add_profile_flags(CLI::App& command, ProfileFlags& profile) {
    CLI::Option* release = command.add_flag("--release", profile.release, "Use the release preset");
    CLI::Option* dist = command.add_flag("--dist", profile.dist, "Use the dist preset");
    CLI::Option* named = command.add_option("--profile", profile.profile, "Use the named preset");
    release->excludes(dist)->excludes(named);
    dist->excludes(named);
}

void add_member_option(CLI::App& command, std::optional<std::string>& member,
                       const std::string& description) {
    command.add_option("-p,--member", member, description);
}

CommandEntry register_new(CLI::App& app, OptionValues& values) {
    CLI::App* command =
        add_command(app, "new", "Create a workspace in a new folder", "brace new demo --static");
    command->add_option("name", values.new_name, "Workspace and first member name")->required();
    add_workspace_flags(*command, values.new_flags);
    command->add_option("--path", values.new_flags.path, "Folder to create (default ./<name>)");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                const WorkspaceFlags& flags = values.new_flags;
                return Request{NewRequest{.name = values.new_name,
                                          .kind = chosen_kind(flags.kind),
                                          .cxx_std = flags.cxx_std,
                                          .vcs = vcs_from(flags.vcs),
                                          .ci = !flags.no_ci,
                                          .path = optional_user_path(flags.path, "--path")}};
            }};
}

CommandEntry register_init(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(app, "init", "Create a workspace in an existing folder",
                                    "brace init --name demo");
    command->add_option("--name", values.init_name, "Workspace name (default: the folder name)");
    add_workspace_flags(*command, values.init_flags);
    command->add_option("--path", values.init_flags.path, "Folder to set up (default .)");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                const WorkspaceFlags& flags = values.init_flags;
                return Request{InitRequest{.name = values.init_name,
                                           .kind = chosen_kind(flags.kind),
                                           .cxx_std = flags.cxx_std,
                                           .vcs = vcs_from(flags.vcs),
                                           .ci = !flags.no_ci,
                                           .path = optional_user_path(flags.path, "--path")}};
            }};
}

CommandEntry register_add(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(app, "add", "Add a member to the current workspace",
                                    "brace add server --app --dep core");
    command->add_option("name", values.add_name, "Member name")->required();
    add_kind_flags(*command, values.add_kind);
    command->add_option("--dep", values.add_deps, "Library member to link (repeatable)");
    command->add_option("--path", values.add_path,
                        "Member folder (default apps/<name> or libs/<name>)");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                return Request{AddRequest{.name = values.add_name,
                                          .kind = chosen_kind(values.add_kind),
                                          .deps = values.add_deps,
                                          .path = optional_user_path(values.add_path, "--path")}};
            }};
}

CommandEntry register_build(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(app, "build", "Configure if needed, then build",
                                    "brace build --release -p core");
    BuildRequest& build = values.build;
    add_profile_flags(*command, build.profile);
    add_member_option(*command, build.member, "Build only this member's targets");
    command->add_option("-j,--jobs", build.jobs, "Parallel build jobs")
        ->check(CLI::Range(1, std::numeric_limits<int>::max()));
    command->add_option("--target", build.target, "Build only this CMake target");
    command->add_flag("-v,--verbose", build.verbose, "Show the compiler command lines");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                return Request{values.build};
            }};
}

CommandEntry register_run(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(
        app, "run", "Build, then run an app member; arguments after -- go to the program",
        "brace run -p server -- --port 8080");
    add_profile_flags(*command, values.run.profile);
    add_member_option(*command, values.run.member,
                      "The app to run, or the library whose example to run");
    command
        ->add_option("--example", values.run.example,
                     "Build and run the target <member>_example_<NAME> of a library member "
                     "instead of an app; brace_add_example adds one for examples/<NAME>.cpp")
        ->type_name("NAME");
    return {.command = command,
            .takes_passthrough = true,
            .to_request = [&values](std::vector<std::string> args) {
                RunRequest request = values.run;
                request.args = std::move(args);
                return Request{std::move(request)};
            }};
}

CommandEntry register_test(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(
        app, "test", "Build, then run the tests with ctest; arguments after -- go to ctest",
        "brace test --sanitize address -p core");
    add_profile_flags(*command, values.test.profile);
    command->add_option("--sanitize", values.test_sanitize, "Run under a sanitizer")
        ->check(CLI::IsMember({"address", "undefined", "thread", "memory"}));
    add_member_option(*command, values.test.member, "Build and run only this member's tests");
    command->add_option("filter", values.test.filter,
                        "Only tests whose name matches this regular expression (ctest -R)");
    return {.command = command,
            .takes_passthrough = true,
            .to_request = [&values](std::vector<std::string> args) {
                TestRequest request = values.test;
                if (values.test_sanitize) {
                    request.sanitize = sanitizer_from(*values.test_sanitize);
                }
                request.ctest_args = std::move(args);
                return Request{std::move(request)};
            }};
}

CommandEntry register_valgrind(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(
        app, "valgrind",
        "Run the tests or an app under Valgrind; arguments after -- go to ctest or the app",
        "brace valgrind --run -p server");
    command->add_flag("--run", values.valgrind.run_app, "Run one app instead of the tests");
    add_member_option(*command, values.valgrind.member,
                      "Only this member's tests, or with --run the app to run");
    return {.command = command,
            .takes_passthrough = true,
            .to_request = [&values](std::vector<std::string> args) {
                ValgrindRequest request = values.valgrind;
                request.args = std::move(args);
                return Request{std::move(request)};
            }};
}

CommandEntry register_check(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(app, "check", "Run the tests under every available analysis",
                                    "brace check --only asan,valgrind");
    // Split by brace rather than CLI11, which drops empty items: `asan,` must be an error, not
    // a request for asan alone.
    command->add_option("--only", values.check_only,
                        "Comma-separated subset of asan, tsan, valgrind");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                CheckRequest request;
                for (const std::string& list : values.check_only) {
                    const std::vector<std::string> names = split_check_list(list);
                    request.only.insert(request.only.end(), names.begin(), names.end());
                }
                return Request{std::move(request)};
            }};
}

CommandEntry register_coverage(CLI::App& app) {
    CLI::App* command =
        add_command(app, "coverage", "Run the tests and report coverage", "brace coverage");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [](const std::vector<std::string>& /*args*/) {
                return Request{CoverageRequest{}};
            }};
}

CommandEntry register_fmt(CLI::App& app, OptionValues& values) {
    CLI::App* command =
        add_command(app, "fmt", "Format the sources with clang-format", "brace fmt --check");
    command->add_flag("--check", values.fmt.check, "List unformatted files and change nothing");
    add_member_option(*command, values.fmt.member, "Format only this member's files");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                return Request{values.fmt};
            }};
}

CommandEntry register_lint(CLI::App& app, OptionValues& values) {
    CLI::App* command =
        add_command(app, "lint", "Check the sources with clang-tidy", "brace lint -p core");
    command->add_flag("--fix", values.lint.fix, "Apply clang-tidy's fixes");
    add_member_option(*command, values.lint.member, "Check only this member's files");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                return Request{values.lint};
            }};
}

CommandEntry register_clean(CLI::App& app, OptionValues& values) {
    CLI::App* command = add_command(app, "clean", "Delete build/, or one preset's folder in it",
                                    "brace clean --profile asan");
    command->add_option("--profile", values.clean.profile, "Delete only build/<profile>");
    return {.command = command,
            .takes_passthrough = false,
            .to_request = [&values](const std::vector<std::string>& /*args*/) {
                return Request{values.clean};
            }};
}

// CLI11 stores an empty value in a std::optional as std::nullopt, so `--profile ""` would read as
// no --profile at all and `brace clean` would delete every preset. An empty value is usually an
// unset shell variable, so every option that takes a value refuses it instead.
// The validators have empty descriptions: a name would add text to every option's help line.
void reject_empty_values(CLI::App& app) {
    const auto refuse_empty = [](std::string message) {
        return CLI::Validator(
            [message = std::move(message)](const std::string& value) {
                return value.empty() ? message : std::string();
            },
            "");
    };
    // A positional such as `name` may be required, so leaving it out is not a way out.
    const CLI::Validator non_empty_option = refuse_empty(std::string(empty_option_value));
    const CLI::Validator non_empty_positional = refuse_empty("the value is empty; give a value");
    for (CLI::Option* option : app.get_options()) {
        if (option->get_expected_max() > 0) {
            // transform() puts the validator first, so `--vcs ""` gets this message and not the
            // IsMember or Range message for an empty token. The validator does not change values.
            option->transform(option->nonpositional() ? non_empty_option : non_empty_positional);
        }
    }
    for (CLI::App* command : app.get_subcommands([](const CLI::App*) { return true; })) {
        reject_empty_values(*command);
    }
}

std::vector<CommandEntry> register_commands(CLI::App& app, OptionValues& values) {
    return {
        register_new(app, values),      register_init(app, values),  register_add(app, values),
        register_build(app, values),    register_run(app, values),   register_test(app, values),
        register_valgrind(app, values), register_check(app, values), register_coverage(app),
        register_fmt(app, values),      register_lint(app, values),  register_clean(app, values)};
}

// CLI11 starts some messages with "brace: " and a capital letter; brace's own messages start in
// lower case. Words in capitals, such as a name in an option, are left alone.
std::string brace_style_message(std::string message) {
    const std::string program_prefix = std::string(program_name) + ": ";
    if (message.starts_with(program_prefix)) {
        message.erase(0, program_prefix.size());
    }
    if (message.size() > 1 && message.at(0) >= 'A' && message.at(0) <= 'Z' &&
        message.at(1) >= 'a' && message.at(1) <= 'z') {
        message.at(0) = to_lower_ascii(message.at(0));
    }
    return message;
}

// CLI11 reads `--profile=` as a missing value ("1 required TEXT missing"); brace reports it the way
// it reports `--profile ""`.
std::string usage_message(const CLI::ParseError& error, const std::vector<std::string>& own_args) {
    const std::string_view message = error.what();
    for (const std::string& arg : own_args) {
        const bool is_empty_long_value =
            arg.starts_with("--") && arg.find('=') == arg.size() - 1 && arg.size() > 3;
        if (!is_empty_long_value) {
            continue;
        }
        const std::string option = arg.substr(0, arg.size() - 1);
        if (message.starts_with(option + ":")) {
            return option + ": " + std::string(empty_option_value);
        }
    }
    return std::string(message);
}

std::string help_command(const CLI::App& app) {
    const std::vector<CLI::App*> chosen = app.get_subcommands();
    if (chosen.empty()) {
        return "brace --help";
    }
    return "brace " + chosen.back()->get_name() + " --help";
}

void report_usage_error(Console& console, std::string_view message, std::string_view help) {
    console.error(brace_style_message(std::string(message)) + "; run `" + std::string(help) +
                  "` to see the options");
}

const CommandEntry* chosen_command(const std::vector<CommandEntry>& commands) {
    const auto chosen = std::ranges::find_if(
        commands, [](const CommandEntry& entry) { return entry.command->parsed(); });
    return chosen == commands.end() ? nullptr : &*chosen;
}

// Builds the request of the parsed command. Throws UsageError for input CLI11 cannot check.
ParseOutcome build_invocation(const CLI::App& app, const CommandEntry& entry,
                              const OptionValues& values, SplitArguments split) {
    if (split.passthrough && !entry.takes_passthrough) {
        throw UsageError("`brace " + entry.command->get_name() +
                         "` takes no arguments after `--`; see `" + help_command(app) + "`");
    }
    Request request =
        entry.to_request(std::move(split.passthrough).value_or(std::vector<std::string>{}));
    return {.invocation = Invocation{.globals = values.globals, .request = std::move(request)},
            .exit_code = exit_success};
}

int execute(const Invocation& invocation, Console& console, const Environment& env) {
    const HostInfo host = detect_host();
    const PathToolFinder tools(env, host.os);
    SystemProcessRunner system_runner(tools);
    RecordingProcessRunner recording_runner;
    ProcessRunner& runner = invocation.globals.dry_run
                                ? static_cast<ProcessRunner&>(recording_runner)
                                : static_cast<ProcessRunner&>(system_runner);
    DiskFileWriter files;
    Context ctx(console, runner, files, tools, env);
    ctx.set_host(host);
    ctx.set_dry_run(invocation.globals.dry_run);
    try {
        ctx.set_cwd(std::filesystem::current_path());
        return dispatch(ctx, invocation.request);
    } catch (const UsageError& error) {
        console.error(error.what());
        return exit_usage_error;
    } catch (const Error& error) {
        console.error(error.what());
        return exit_failure;
    } catch (const std::exception& error) {
        console.error(std::string("internal error: ") + error.what());
        return exit_failure;
    }
}

} // namespace

ParseOutcome parse_command_line(const std::vector<std::string>& args, std::ostream& out,
                                Console& console) {
    CLI::App app{"Create and drive CMake C++ workspaces, the way cargo does for Rust.",
                 std::string(program_name)};
    app.get_formatter()->label("SUBCOMMAND", "COMMAND");
    app.get_formatter()->label("POSITIONALS", "ARGUMENTS");
    app.set_version_flag("--version", "brace " + std::string(version()),
                         "Print the version and exit");
    app.footer("Run `brace <command> --help` for its options and an example.");
    app.require_subcommand(0, 1);
    OptionValues values;
    app.add_flag("-q,--quiet", values.globals.quiet, "Do not print the commands brace runs");
    app.add_flag("--dry-run", values.globals.dry_run,
                 "Print the commands and files without running or writing anything");
    const std::vector<CommandEntry> commands = register_commands(app, values);
    reject_empty_values(app);

    SplitArguments split = split_passthrough(args);
    // CLI11 takes a vector with the last argument first.
    std::vector<std::string> reversed(split.own.rbegin(), split.own.rend());
    try {
        app.parse(reversed);
    } catch (const CLI::ParseError& error) {
        if (error.get_exit_code() == static_cast<int>(CLI::ExitCodes::Success)) {
            return {.invocation = std::nullopt, .exit_code = app.exit(error, out, out)};
        }
        report_usage_error(console, usage_message(error, split.own), help_command(app));
        return {.invocation = std::nullopt, .exit_code = exit_usage_error};
    }
    const CommandEntry* entry = chosen_command(commands);
    if (entry == nullptr) {
        out << app.help();
        return {.invocation = std::nullopt, .exit_code = exit_success};
    }
    std::string problem;
    try {
        return build_invocation(app, *entry, values, std::move(split));
    } catch (const UsageError& error) {
        problem = error.what();
    }
    console.error(problem);
    return {.invocation = std::nullopt, .exit_code = exit_usage_error};
}

int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    const SystemEnvironment env;
    const bool color = should_use_color(prepare_stderr_for_color(), env);
    Console parse_console(out, err, color, false);
    const ParseOutcome outcome = parse_command_line(args, out, parse_console);
    if (!outcome.invocation) {
        return outcome.exit_code;
    }
    Console console(out, err, color, outcome.invocation->globals.quiet);
    return execute(*outcome.invocation, console, env);
}

} // namespace brace::cli
