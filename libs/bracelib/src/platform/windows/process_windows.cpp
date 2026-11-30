#include "bracelib/errors.hpp"
#include "bracelib/process.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/windows_args.hpp"
#include "unique_handle.hpp"
#include "wide_string.hpp"
#include "windows_error.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace brace {

namespace {

// cmd.exe runs `.bat` and `.cmd` files and parses their arguments again with its own rules, so
// an argument could run a second command. Only real executables are started.
void require_windows_executable(const std::filesystem::path& program) {
    std::wstring extension = program.extension().wstring();
    std::ranges::transform(extension, extension.begin(), [](wchar_t c) {
        return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c;
    });
    if (extension != L".exe" && extension != L".com") {
        throw Error("cannot start `" + utf8_from_path(program) +
                    "`: brace runs only .exe and .com files, not batch files or scripts; "
                    "use the path of the program's .exe");
    }
}

bool same_variable_name(std::wstring_view left, std::wstring_view right) noexcept {
    return CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
                                static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

// Windows keeps per-drive working directories in hidden variables named like `=C:`, so the
// name ends at the first `=` after the first character.
std::wstring_view variable_name(std::wstring_view entry) noexcept {
    return entry.substr(0, entry.find(L'=', 1));
}

std::vector<std::wstring> current_environment() {
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block(
        GetEnvironmentStringsW(), &FreeEnvironmentStringsW);
    if (block == nullptr) {
        throw Error("could not read the environment for a child process");
    }
    std::vector<std::wstring> entries;
    for (const wchar_t* cursor = block.get(); *cursor != L'\0';) {
        const std::wstring_view entry(cursor);
        entries.emplace_back(entry);
        cursor += entry.size() + 1;
    }
    return entries;
}

void remove_variable(std::vector<std::wstring>& entries, std::wstring_view name) {
    std::erase_if(entries, [&](const std::wstring& entry) {
        return same_variable_name(variable_name(entry), name);
    });
}

// The environment block CreateProcessW takes: NAME=value strings, each ending in NUL, sorted
// without regard to case as Windows requires, and a final NUL.
std::wstring environment_block(const Command& command) {
    std::vector<std::wstring> entries = current_environment();
    for (const std::string& name : command.unset_env) {
        remove_variable(entries, wide_from_utf8(name, "an environment variable name"));
    }
    for (const auto& [name, value] : command.env) {
        const std::wstring wide_name = wide_from_utf8(name, "an environment variable name");
        remove_variable(entries, wide_name);
        entries.push_back(wide_name + L'=' +
                          wide_from_utf8(value, "environment variable `" + name + "`"));
    }
    std::ranges::sort(entries, [](const std::wstring& left, const std::wstring& right) {
        const std::wstring_view left_name = variable_name(left);
        const std::wstring_view right_name = variable_name(right);
        return CompareStringOrdinal(left_name.data(), static_cast<int>(left_name.size()),
                                    right_name.data(), static_cast<int>(right_name.size()),
                                    TRUE) == CSTR_LESS_THAN;
    });
    std::wstring block;
    for (const std::wstring& entry : entries) {
        block += entry;
        block += L'\0';
    }
    block += L'\0';
    return block;
}

std::wstring command_line(const std::filesystem::path& program, const Command& command) {
    std::vector<std::string> arguments;
    arguments.reserve(command.args.size() + 1);
    arguments.push_back(utf8_from_path(program));
    arguments.insert(arguments.end(), command.args.begin(), command.args.end());
    return wide_from_utf8(join_windows_command_line(arguments),
                          "an argument for `" + command.program + "`");
}

// A copy of one of brace's handles that the child may inherit, or no handle when brace has none
// (a GUI parent, or a closed stream).
UniqueHandle inheritable_copy(HANDLE source) {
    if (source == nullptr || source == INVALID_HANDLE_VALUE) {
        return {};
    }
    HANDLE copy = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &copy, 0, TRUE,
                        DUPLICATE_SAME_ACCESS) == 0) {
        throw_last_error("could not pass the standard streams to a child process");
    }
    return UniqueHandle(copy);
}

// The handles a child gets as stdin, stdout and stderr; stdout and stderr may be the same one.
struct ChildStreams {
    UniqueHandle input;
    UniqueHandle output;
    std::optional<UniqueHandle> error; // empty: stderr shares the output handle
};

HANDLE error_handle(const ChildStreams& streams) noexcept {
    return streams.error.has_value() ? streams.error->get() : streams.output.get();
}

// Restricts inheritance to the listed handles, so a child never receives another handle brace
// happens to hold as inheritable.
class InheritedHandleList final {
public:
    explicit InheritedHandleList(std::vector<HANDLE> handles) : handles_(std::move(handles)) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        memory_.reset(HeapAlloc(GetProcessHeap(), 0, size));
        if (memory_ == nullptr) {
            throw Error("out of memory while starting a child process");
        }
        auto* const list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory_.get());
        if (InitializeProcThreadAttributeList(list, 1, 0, &size) == 0) {
            throw_last_error("could not prepare a child process");
        }
        list_.reset(list);
        if (UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                      static_cast<void*>(handles_.data()),
                                      handles_.size() * sizeof(HANDLE), nullptr, nullptr) == 0) {
            throw_last_error("could not prepare a child process");
        }
    }

    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const noexcept { return list_.get(); }

private:
    struct HeapDeleter {
        void operator()(void* memory) const noexcept { HeapFree(GetProcessHeap(), 0, memory); }
    };
    struct ListDeleter {
        void operator()(LPPROC_THREAD_ATTRIBUTE_LIST list) const noexcept {
            DeleteProcThreadAttributeList(list);
        }
    };

    // The attribute list points into this vector, so it lives as long as the list.
    std::vector<HANDLE> handles_;
    // Declared before list_ so the list is deleted before its memory is freed.
    std::unique_ptr<void, HeapDeleter> memory_;
    std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>, ListDeleter> list_;
};

std::vector<HANDLE> handles_to_inherit(const ChildStreams& streams) {
    std::vector<HANDLE> handles;
    for (HANDLE handle : {streams.input.get(), streams.output.get(), error_handle(streams)}) {
        if (handle != nullptr && std::ranges::find(handles, handle) == handles.end()) {
            handles.push_back(handle);
        }
    }
    return handles;
}

UniqueHandle start_process(const std::filesystem::path& program, const Command& command,
                           const ChildStreams& streams) {
    std::wstring line = command_line(program, command);
    std::wstring environment = command.env.empty() && command.unset_env.empty()
                                   ? std::wstring()
                                   : environment_block(command);
    const std::wstring working_dir =
        command.working_dir.empty() ? std::wstring() : command.working_dir.wstring();

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = streams.input.get();
    startup.StartupInfo.hStdOutput = streams.output.get();
    startup.StartupInfo.hStdError = error_handle(streams);

    DWORD flags = CREATE_UNICODE_ENVIRONMENT;
    std::vector<HANDLE> inherited = handles_to_inherit(streams);
    const bool inherits_handles = !inherited.empty();
    std::optional<InheritedHandleList> handle_list;
    if (inherits_handles) {
        handle_list.emplace(std::move(inherited));
        startup.lpAttributeList = handle_list->get();
        flags |= EXTENDED_STARTUPINFO_PRESENT;
    }

    PROCESS_INFORMATION process{};
    if (CreateProcessW(program.c_str(), line.data(), nullptr, nullptr,
                       inherits_handles ? TRUE : FALSE, flags,
                       environment.empty() ? nullptr : environment.data(),
                       working_dir.empty() ? nullptr : working_dir.c_str(), &startup.StartupInfo,
                       &process) == 0) {
        throw_last_error("could not start `" + command.program + "`", program.native());
    }
    CloseHandle(process.hThread);
    return UniqueHandle(process.hProcess);
}

int wait_for_exit(const UniqueHandle& process, std::string_view program) {
    if (WaitForSingleObject(process.get(), INFINITE) == WAIT_FAILED) {
        throw_last_error("could not wait for `" + std::string(program) + "`");
    }
    DWORD exit_code = 0;
    if (GetExitCodeProcess(process.get(), &exit_code) == 0) {
        throw_last_error("could not read the exit code of `" + std::string(program) + "`");
    }
    // Crash codes such as 0xC0000005 come back negative; returning them from main gives the same
    // 32-bit value back to whoever started brace.
    return static_cast<int>(exit_code);
}

std::string read_to_end(const UniqueHandle& pipe, std::string_view program) {
    constexpr DWORD chunk_size = 4096;
    std::array<char, chunk_size> chunk{};
    std::string output;
    for (;;) {
        DWORD bytes_read = 0;
        if (ReadFile(pipe.get(), chunk.data(), chunk_size, &bytes_read, nullptr) == 0) {
            if (GetLastError() == ERROR_BROKEN_PIPE) {
                break;
            }
            throw_last_error("could not read the output of `" + std::string(program) + "`");
        }
        if (bytes_read == 0) {
            break;
        }
        output.append(chunk.data(), bytes_read);
    }
    return output;
}

} // namespace

int SystemProcessRunner::run(const Command& command) {
    const std::filesystem::path program = program_to_start(command);
    require_windows_executable(program);
    const ChildStreams streams{.input = inheritable_copy(GetStdHandle(STD_INPUT_HANDLE)),
                               .output = inheritable_copy(GetStdHandle(STD_OUTPUT_HANDLE)),
                               .error = inheritable_copy(GetStdHandle(STD_ERROR_HANDLE))};
    const UniqueHandle process = start_process(program, command, streams);
    return wait_for_exit(process, command.program);
}

CapturedOutput SystemProcessRunner::capture(const Command& command) {
    const std::filesystem::path program = program_to_start(command);
    require_windows_executable(program);

    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    if (CreatePipe(&read_end, &write_end, nullptr, 0) == 0) {
        throw_last_error("could not capture the output of `" + command.program + "`");
    }
    UniqueHandle reader(read_end);
    UniqueHandle writer(write_end);

    UniqueHandle process;
    {
        // The child's copy of the write end must be the only one left open, or the read below
        // would never see the end of the output.
        const ChildStreams streams{.input = inheritable_copy(GetStdHandle(STD_INPUT_HANDLE)),
                                   .output = inheritable_copy(writer.get()),
                                   .error = std::nullopt};
        process = start_process(program, command, streams);
        writer.reset();
    }
    std::string output;
    std::exception_ptr read_error;
    try {
        output = read_to_end(reader, command.program);
    } catch (...) {
        read_error = std::current_exception();
    }
    if (read_error) {
        // Closing the read end first makes a child still writing fail instead of blocking. The
        // wait result is ignored because the read error is the one worth reporting.
        reader.reset();
        static_cast<void>(WaitForSingleObject(process.get(), INFINITE));
        std::rethrow_exception(read_error);
    }
    return {.exit_code = wait_for_exit(process, command.program), .output = std::move(output)};
}

} // namespace brace
