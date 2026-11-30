#include "bracelib/process.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/windows_args.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace brace {

namespace {

// Quotes the arguments the Windows command line quotes, so a displayed command shows the same
// argument boundaries as the line Windows receives.
std::string display_argument(std::string_view argument) {
    if (!needs_windows_quotes(argument)) {
        return std::string(argument);
    }
    std::string quoted = "\"";
    for (const char c : argument) {
        if (c == '"') {
            quoted += '\\';
        }
        quoted += c;
    }
    quoted += '"';
    return quoted;
}

bool contains_nul(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

void validate_environment_override(std::string_view name, std::string_view value) {
    if (name.empty()) {
        throw Error("an environment variable for a child process has an empty name");
    }
    // The OS stores `NAME=value` and splits it at the first `=`, so such a name would set a
    // different variable.
    if (name.find('=') != std::string_view::npos || contains_nul(name)) {
        throw Error("environment variable name `" + std::string(name) +
                    "` for a child process contains `=` or a NUL character");
    }
    if (contains_nul(value)) {
        throw Error("environment variable `" + std::string(name) +
                    "` for a child process contains a NUL character");
    }
}

void require_working_directory(const Command& command) {
    if (command.working_dir.empty()) {
        return;
    }
    // Checked before starting because the OS reports a missing folder with the same error as a
    // missing program. is_directory also fails for a file and for a folder brace may not read.
    std::error_code error;
    if (!std::filesystem::is_directory(command.working_dir, error)) {
        throw Error("cannot run `" + command.program + "` in `" +
                    utf8_from_path(command.working_dir) +
                    "`: it is not an existing folder brace can use");
    }
}

} // namespace

Command make_command(std::string program, std::vector<std::string> args,
                     std::filesystem::path working_dir) {
    return Command{.program = std::move(program),
                   .args = std::move(args),
                   .working_dir = std::move(working_dir),
                   .env = {},
                   .unset_env = {}};
}

std::string display_command(const Command& command) {
    std::string line = display_argument(command.program);
    for (const std::string& argument : command.args) {
        line += ' ';
        line += display_argument(argument);
    }
    return line;
}

void validate_command(const Command& command) {
    if (command.program.empty()) {
        throw Error("a child process has no program name");
    }
    if (contains_nul(command.program)) {
        throw Error("the program name of a child process contains a NUL character");
    }
    for (const std::string& argument : command.args) {
        if (contains_nul(argument)) {
            throw Error("an argument for `" + command.program + "` contains a NUL character");
        }
    }
    if (command.working_dir.native().find(std::filesystem::path::value_type{}) !=
        std::filesystem::path::string_type::npos) {
        throw Error("the working directory for `" + command.program + "` contains a NUL character");
    }
    for (const auto& [name, value] : command.env) {
        validate_environment_override(name, value);
    }
    for (const std::string& name : command.unset_env) {
        validate_environment_override(name, "");
    }
}

int RecordingProcessRunner::run(const Command& command) {
    return record(command);
}

CapturedOutput RecordingProcessRunner::capture(const Command& command) {
    const int exit_code = record(command);
    const auto output = outputs_.find(command.program);
    return {.exit_code = exit_code,
            .output = output == outputs_.end() ? std::string() : output->second};
}

void RecordingProcessRunner::script_exit_code(std::string program, int exit_code) {
    exit_codes_.insert_or_assign(std::move(program), exit_code);
}

void RecordingProcessRunner::script_output(std::string program, std::string output) {
    outputs_.insert_or_assign(std::move(program), std::move(output));
}

int RecordingProcessRunner::record(const Command& command) {
    validate_command(command);
    commands_.push_back(command);
    const auto exit_code = exit_codes_.find(command.program);
    return exit_code == exit_codes_.end() ? 0 : exit_code->second;
}

std::filesystem::path SystemProcessRunner::program_to_start(const Command& command) const {
    validate_command(command);
    require_working_directory(command);
    return resolve(command.program);
}

std::filesystem::path SystemProcessRunner::resolve(std::string_view program) const {
    if (is_bare_program_name(program)) {
        return require_tool(*tools_, program, "install it or add its folder to PATH");
    }
    // A path, for example from BRACE_CLANG_FORMAT, is never searched on PATH, so advice about
    // PATH would send the user the wrong way.
    std::optional<std::filesystem::path> found = tools_->find(program);
    if (!found) {
        throw Error("`" + std::string(program) +
                    "` is not a program brace can run; give the absolute path of an existing "
                    "executable (on Windows an .exe or .com file)");
    }
    return *std::move(found);
}

} // namespace brace
