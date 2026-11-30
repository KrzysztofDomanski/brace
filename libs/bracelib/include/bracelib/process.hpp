#pragma once

#include "bracelib/tools.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

// A child process to start: the program and its arguments as a vector, never a shell line.
struct Command {
    std::string program; // "cmake", or an absolute path
    std::vector<std::string> args;
    std::filesystem::path working_dir;                    // empty: inherit
    std::vector<std::pair<std::string, std::string>> env; // set or override for the child only
    std::vector<std::string> unset_env; // removed from the child's environment before `env` applies
};

// A command that inherits brace's environment unchanged. Callers that set or clear variables
// fill `env` and `unset_env` afterwards.
[[nodiscard]] Command make_command(std::string program, std::vector<std::string> args,
                                   std::filesystem::path working_dir = {});

// What a captured child wrote to stdout and stderr, merged in the order it wrote them.
struct CapturedOutput {
    int exit_code = 0;
    std::string output;
};

// The command as one line for people to read, e.g. "cmake --build --preset dev". Arguments that
// are empty or contain whitespace or quotes are wrapped in double quotes, with inner quotes
// escaped. For display only: the process runner never parses this string.
[[nodiscard]] std::string display_command(const Command& command);

// Throws Error when the OS cannot carry the command as given: a NUL in the program, an argument,
// the working directory or the environment, or an environment name that is empty or contains
// `=`. Every runner checks this, so a dry run rejects the same commands a real run would.
void validate_command(const Command& command);

// Starts child processes. Commands take it by reference so `--dry-run` and tests can swap in
// RecordingProcessRunner and nothing is started.
class ProcessRunner {
public:
    virtual ~ProcessRunner() = default;

    // Runs the command with brace's own stdin, stdout and stderr and returns its exit code. A
    // child that fails is not an error; only a child that cannot be started throws Error.
    virtual int run(const Command& command) = 0;
    // Runs the command with stdout and stderr captured into one string.
    virtual CapturedOutput capture(const Command& command) = 0;

protected:
    ProcessRunner() = default;
    ProcessRunner(const ProcessRunner&) = default;
    ProcessRunner(ProcessRunner&&) = default;
    ProcessRunner& operator=(const ProcessRunner&) = default;
    ProcessRunner& operator=(ProcessRunner&&) = default;
};

// Records every command and starts nothing. Exit codes and output are scripted per program name
// as it appears in Command::program; unscripted programs exit 0 with no output.
class RecordingProcessRunner final : public ProcessRunner {
public:
    int run(const Command& command) override;
    CapturedOutput capture(const Command& command) override;

    void script_exit_code(std::string program, int exit_code);
    void script_output(std::string program, std::string output);

    [[nodiscard]] const std::vector<Command>& commands() const noexcept { return commands_; }

private:
    int record(const Command& command);

    std::vector<Command> commands_;
    std::map<std::string, int, std::less<>> exit_codes_;
    std::map<std::string, std::string, std::less<>> outputs_;
};

// Starts real processes from an argument vector, never through a shell. The program is resolved
// with the ToolFinder; on Windows only `.exe` and `.com` files are started, because cmd.exe would
// parse the arguments of a `.bat` or `.cmd` file again. Environment overrides are applied on top
// of brace's own environment. On POSIX a child killed by a signal reports 128 + the signal number.
class SystemProcessRunner final : public ProcessRunner {
public:
    explicit SystemProcessRunner(const ToolFinder& tools) noexcept : tools_(&tools) {}

    int run(const Command& command) override;
    CapturedOutput capture(const Command& command) override;

private:
    // The absolute path of the command's program. Throws Error when the command cannot be
    // started: validate_command rejects it, its working directory is not a usable folder, or
    // resolve fails.
    [[nodiscard]] std::filesystem::path program_to_start(const Command& command) const;
    // Throws Error naming the program when it is not on PATH or is not a runnable file.
    [[nodiscard]] std::filesystem::path resolve(std::string_view program) const;

    const ToolFinder* tools_;
};

} // namespace brace
