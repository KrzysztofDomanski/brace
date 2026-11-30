#include "brace/cli.hpp"
#include "bracelib/console.hpp"

#include <cstdio>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32

// shellapi.h uses types that windows.h declares, so the order matters.
// clang-format off
#include <windows.h>
#include <shellapi.h>
// clang-format on

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#endif

namespace {

// cli::run reports every error itself; this catches what escapes before or after it, such as
// running out of memory while copying the arguments. The message is fixed text: building or
// escaping a longer one could throw again.
int report_internal_error() noexcept {
    std::fputs("error: internal error before the command could finish; try again\n", stderr);
    return brace::cli::exit_failure;
}

#ifdef _WIN32

// Console output is switched to UTF-8 for brace's run and switched back afterwards, because the
// code page belongs to the console window, not to brace.
class Utf8ConsoleOutput final {
public:
    Utf8ConsoleOutput() noexcept : previous_(GetConsoleOutputCP()) { SetConsoleOutputCP(CP_UTF8); }
    Utf8ConsoleOutput(const Utf8ConsoleOutput&) = delete;
    Utf8ConsoleOutput& operator=(const Utf8ConsoleOutput&) = delete;
    Utf8ConsoleOutput(Utf8ConsoleOutput&&) = delete;
    Utf8ConsoleOutput& operator=(Utf8ConsoleOutput&&) = delete;
    ~Utf8ConsoleOutput() {
        if (previous_ != 0) {
            SetConsoleOutputCP(previous_);
        }
    }

private:
    UINT previous_;
};

struct LocalFreeDeleter {
    void operator()(wchar_t** arguments) const noexcept {
        LocalFree(static_cast<HLOCAL>(arguments));
    }
};

// Empty when the argument holds an unpaired surrogate, which has no UTF-8 form.
std::optional<std::string> utf8_argument(const wchar_t* argument) {
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, nullptr, 0,
                                           nullptr, nullptr);
    if (length <= 0) {
        return std::nullopt;
    }
    std::string utf8(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, utf8.data(), length, nullptr,
                        nullptr);
    utf8.pop_back(); // the terminating NUL the call wrote
    return utf8;
}

// The arguments after the program name, as UTF-8. argv from main() is in the ANSI code page,
// which cannot hold most non-ASCII names, so they are read from the UTF-16 command line. Empty
// when the command line cannot be read or holds text with no UTF-8 form.
std::optional<std::vector<std::string>> utf8_arguments() {
    int count = 0;
    const std::unique_ptr<wchar_t*, LocalFreeDeleter> arguments(
        CommandLineToArgvW(GetCommandLineW(), &count));
    if (!arguments || count < 1) {
        return std::nullopt;
    }
    std::vector<std::string> converted;
    for (const wchar_t* argument :
         std::span(arguments.get(), static_cast<std::size_t>(count)).subspan(1)) {
        std::optional<std::string> utf8 = utf8_argument(argument);
        if (!utf8) {
            return std::nullopt;
        }
        converted.push_back(std::move(*utf8));
    }
    return converted;
}

int run_brace() {
    const Utf8ConsoleOutput utf8_output;
    const std::optional<std::vector<std::string>> args = utf8_arguments();
    if (!args) {
        brace::Console console(std::cout, std::cerr, false, false);
        console.error("the command line could not be read as Unicode; check the arguments");
        return brace::cli::exit_usage_error;
    }
    return brace::cli::run(*args, std::cout, std::cerr);
}

#endif

} // namespace

#ifdef _WIN32

int main() {
    try {
        return run_brace();
    } catch (const std::exception&) {
        return report_internal_error();
    }
}

#else

int main(int argc, char** argv) {
    try {
        // argv[0] is the program itself; argc can be 0 when a parent passes no arguments at all.
        const std::vector<std::string> args =
            argc > 0 ? std::vector<std::string>(argv + 1, argv + argc) : std::vector<std::string>();
        return brace::cli::run(args, std::cout, std::cerr);
    } catch (const std::exception&) {
        return report_internal_error();
    }
}

#endif
