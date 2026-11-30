#include "bracelib/environment.hpp"
#include "bracelib/errors.hpp"
#include "wide_string.hpp"

#include <windows.h>

#include <cstddef>
#include <string>

namespace brace {

std::optional<std::string> SystemEnvironment::get(std::string_view name) const {
    if (name.empty() || name.find_first_of(std::string_view("=\0", 2)) != std::string_view::npos) {
        return std::nullopt;
    }
    const std::wstring wide_name = wide_from_utf8(name, "an environment variable name");
    std::wstring value;
    // The variable can change size between the two calls, so ask until the buffer is enough.
    for (;;) {
        // On success the result excludes the terminating NUL; when the buffer is too small it is
        // the size needed including the NUL. A set but empty variable also returns 0, so the
        // error code tells it apart from a missing one.
        SetLastError(ERROR_SUCCESS);
        const DWORD result = GetEnvironmentVariableW(wide_name.c_str(), value.data(),
                                                     static_cast<DWORD>(value.size() + 1));
        if (result == 0) {
            const DWORD error = GetLastError();
            if (error == ERROR_ENVVAR_NOT_FOUND) {
                return std::nullopt;
            }
            if (error != ERROR_SUCCESS) {
                throw Error("could not read environment variable `" + std::string(name) +
                            "`: Windows error " + std::to_string(error));
            }
            return std::string();
        }
        if (result <= value.size()) {
            value.resize(result);
            return utf8_from_wide(value, "environment variable `" + std::string(name) + "`");
        }
        value.resize(static_cast<std::size_t>(result) - 1);
    }
}

} // namespace brace
