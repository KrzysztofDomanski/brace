#include "bracelib/version.hpp"

namespace brace {

std::string_view version() noexcept {
    return BRACE_VERSION;
}

} // namespace brace
