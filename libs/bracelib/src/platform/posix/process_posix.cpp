#include "bracelib/errors.hpp"
#include "bracelib/process.hpp"
#include "process_environment.hpp"

#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {

namespace {

// Shells report a child killed by signal N as exit code 128 + N; brace does the same.
constexpr int signal_exit_base = 128;

[[noreturn]] void throw_system_error(std::string_view context, int code) {
    throw Error(std::string(context) + ": " + std::generic_category().message(code));
}

// Owns a file descriptor and closes it once.
class FileDescriptor final {
public:
    explicit FileDescriptor(int descriptor) noexcept : descriptor_(descriptor) {}
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&&) = delete;
    FileDescriptor& operator=(FileDescriptor&&) = delete;
    ~FileDescriptor() { reset(); }

    [[nodiscard]] int get() const noexcept { return descriptor_; }

    void reset() noexcept {
        if (descriptor_ >= 0) {
            ::close(descriptor_);
            descriptor_ = -1;
        }
    }

private:
    int descriptor_;
};

// The steps the child runs between fork and exec, in the order they are added.
class SpawnFileActions final {
public:
    SpawnFileActions() {
        const int result = posix_spawn_file_actions_init(&actions_);
        if (result != 0) {
            throw_system_error("could not prepare a child process", result);
        }
    }
    SpawnFileActions(const SpawnFileActions&) = delete;
    SpawnFileActions& operator=(const SpawnFileActions&) = delete;
    SpawnFileActions(SpawnFileActions&&) = delete;
    SpawnFileActions& operator=(SpawnFileActions&&) = delete;
    ~SpawnFileActions() { posix_spawn_file_actions_destroy(&actions_); }

    void change_directory(const std::filesystem::path& directory) {
        // The _np form is the one glibc (2.29+), musl and macOS (10.15+) all provide. macOS 26
        // deprecates it in favour of posix_spawn_file_actions_addchdir, which older macOS and
        // older glibc lack, so the deprecation warning is silenced here.
#ifdef __APPLE__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
        check(posix_spawn_file_actions_addchdir_np(&actions_, directory.c_str()));
#ifdef __APPLE__
#pragma clang diagnostic pop
#endif
    }
    void duplicate(int source, int target) {
        check(posix_spawn_file_actions_adddup2(&actions_, source, target));
    }
    void close(int descriptor) { check(posix_spawn_file_actions_addclose(&actions_, descriptor)); }

    [[nodiscard]] const posix_spawn_file_actions_t* get() const noexcept { return &actions_; }

private:
    static void check(int result) {
        if (result != 0) {
            throw_system_error("could not prepare a child process", result);
        }
    }

    posix_spawn_file_actions_t actions_{};
};

// posix_spawn takes `char* const[]` ending in a null pointer. The pointers refer into `strings`,
// which must outlive them.
std::vector<char*> null_terminated(std::vector<std::string>& strings) {
    std::vector<char*> pointers;
    pointers.reserve(strings.size() + 1);
    for (std::string& text : strings) {
        pointers.push_back(text.data());
    }
    pointers.push_back(nullptr);
    return pointers;
}

std::vector<std::string> child_environment(const Command& command) {
    std::vector<std::string> entries;
    for (const std::string_view entry : process_environment()) {
        entries.emplace_back(entry);
    }
    const auto remove_variable = [&entries](std::string_view name) {
        std::erase_if(entries,
                      [&](const std::string& entry) { return variable_name(entry) == name; });
    };
    for (const std::string& name : command.unset_env) {
        remove_variable(name);
    }
    for (const auto& [name, value] : command.env) {
        remove_variable(name);
        std::string entry = name;
        entry += '=';
        entry += value;
        entries.push_back(std::move(entry));
    }
    return entries;
}

pid_t start_process(const std::filesystem::path& program, const Command& command,
                    SpawnFileActions& actions) {
    if (!command.working_dir.empty()) {
        actions.change_directory(command.working_dir);
    }
    std::vector<std::string> arguments;
    arguments.reserve(command.args.size() + 1);
    arguments.push_back(program.native());
    arguments.insert(arguments.end(), command.args.begin(), command.args.end());
    std::vector<std::string> environment = child_environment(command);
    const std::vector<char*> argument_pointers = null_terminated(arguments);
    const std::vector<char*> environment_pointers = null_terminated(environment);

    pid_t process = 0;
    const int result = posix_spawn(&process, program.c_str(), actions.get(), nullptr,
                                   argument_pointers.data(), environment_pointers.data());
    if (result != 0) {
        throw_system_error("could not start `" + command.program + "`", result);
    }
    return process;
}

int wait_for_exit(pid_t process, std::string_view program) {
    int status = 0;
    while (waitpid(process, &status, 0) == -1) {
        const int code = errno;
        if (code != EINTR) {
            throw_system_error("could not wait for `" + std::string(program) + "`", code);
        }
    }
    if (WIFSIGNALED(status)) {
        return signal_exit_base + WTERMSIG(status);
    }
    return WEXITSTATUS(status);
}

// Waits for a child whose output could not be read, so it does not stay a zombie. Errors are
// ignored because the read error is the one to report.
void reap(pid_t process) noexcept {
    int status = 0;
    while (waitpid(process, &status, 0) == -1 && errno == EINTR) {
    }
}

std::string read_to_end(const FileDescriptor& pipe, std::string_view program) {
    constexpr std::size_t chunk_size = 4096;
    std::array<char, chunk_size> chunk{};
    std::string output;
    for (;;) {
        const ssize_t count = ::read(pipe.get(), chunk.data(), chunk.size());
        if (count == 0) {
            return output;
        }
        if (count < 0) {
            const int code = errno;
            if (code != EINTR) {
                throw_system_error("could not read the output of `" + std::string(program) + "`",
                                   code);
            }
            continue;
        }
        output.append(chunk.data(), static_cast<std::size_t>(count));
    }
}

bool is_standard_stream(int descriptor) noexcept {
    return descriptor == STDIN_FILENO || descriptor == STDOUT_FILENO || descriptor == STDERR_FILENO;
}

} // namespace

int SystemProcessRunner::run(const Command& command) {
    const std::filesystem::path program = program_to_start(command);
    SpawnFileActions actions;
    const pid_t process = start_process(program, command, actions);
    return wait_for_exit(process, command.program);
}

CapturedOutput SystemProcessRunner::capture(const Command& command) {
    const std::filesystem::path program = program_to_start(command);

    std::array<int, 2> pipe_ends{-1, -1};
    if (::pipe(pipe_ends.data()) != 0) {
        throw_system_error("could not capture the output of `" + command.program + "`", errno);
    }
    FileDescriptor reader(std::get<0>(pipe_ends));
    FileDescriptor writer(std::get<1>(pipe_ends));

    // The child keeps only stdout and stderr pointing at the pipe. Its other copies are closed,
    // or the read below would wait for them and never see the end of the output. When brace was
    // started with stdout or stderr closed, the pipe can land on fd 1 or 2 and must stay open.
    SpawnFileActions actions;
    actions.close(reader.get());
    actions.duplicate(writer.get(), STDOUT_FILENO);
    actions.duplicate(writer.get(), STDERR_FILENO);
    if (!is_standard_stream(writer.get())) {
        actions.close(writer.get());
    }
    const pid_t process = start_process(program, command, actions);
    writer.reset();

    std::string output;
    std::exception_ptr read_error;
    try {
        output = read_to_end(reader, command.program);
    } catch (...) {
        read_error = std::current_exception();
    }
    if (read_error) {
        // Closing the read end first makes a child still writing fail instead of blocking.
        reader.reset();
        reap(process);
        std::rethrow_exception(read_error);
    }
    return {.exit_code = wait_for_exit(process, command.program), .output = std::move(output)};
}

} // namespace brace
