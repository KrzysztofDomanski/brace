#include "wide_string.hpp"

#include "bracelib/errors.hpp"

#include <windows.h>

#include <climits>
#include <cstddef>

namespace brace {

namespace {

// Win32 conversion functions take int lengths.
void require_int_length(std::size_t size, std::string_view what) {
    if (size > static_cast<std::size_t>(INT_MAX)) {
        throw Error(std::string(what) + " is too long");
    }
}

} // namespace

std::wstring wide_from_utf8(std::string_view text, std::string_view what) {
    if (text.empty()) {
        return {};
    }
    require_int_length(text.size(), what);
    const int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                                static_cast<int>(text.size()), nullptr, 0);
    if (wide_length == 0) {
        throw Error(std::string(what) + " is not valid UTF-8");
    }
    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        wide.data(), wide_length);
    return wide;
}

std::string utf8_from_wide(std::wstring_view text, std::string_view what) {
    if (text.empty()) {
        return {};
    }
    require_int_length(text.size(), what);
    const int narrow_length =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (narrow_length == 0) {
        throw Error(std::string(what) + " is not valid Unicode");
    }
    std::string narrow(static_cast<std::size_t>(narrow_length), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        narrow.data(), narrow_length, nullptr, nullptr);
    return narrow;
}

} // namespace brace
