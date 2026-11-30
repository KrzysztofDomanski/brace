#include "bracelib/terminal.hpp"

#include <windows.h>

namespace brace {

bool prepare_stderr_for_color() noexcept {
    HANDLE stderr_handle = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode = 0;
    // GetConsoleMode fails for pipes and files, which are not terminals.
    if (stderr_handle == INVALID_HANDLE_VALUE || stderr_handle == nullptr ||
        GetConsoleMode(stderr_handle, &mode) == 0) {
        return false;
    }
    if ((mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0) {
        return true;
    }
    return SetConsoleMode(stderr_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}

} // namespace brace
