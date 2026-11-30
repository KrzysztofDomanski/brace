#include "bracelib/terminal.hpp"

#include <unistd.h>

namespace brace {

bool prepare_stderr_for_color() noexcept {
    return isatty(STDERR_FILENO) == 1;
}

} // namespace brace
