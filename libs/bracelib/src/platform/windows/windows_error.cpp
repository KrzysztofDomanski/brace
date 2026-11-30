#include "windows_error.hpp"

#include "bracelib/errors.hpp"
#include "wide_string.hpp"

#include <windows.h>

#include <array>
#include <cstddef>
#include <string>

namespace brace {

namespace {

std::size_t leading_digits(std::wstring_view text) noexcept {
    const std::size_t end = text.find_first_not_of(L"0123456789");
    return end == std::wstring_view::npos ? text.size() : end;
}

// Some system texts carry insert markers, as in "%1 is not a valid Win32 application", which
// FORMAT_MESSAGE_IGNORE_INSERTS leaves in place. Each one is replaced with the subject, or the
// numeric code is used when there is no subject to name.
std::wstring fill_inserts(std::wstring_view text, std::wstring_view subject, DWORD code) {
    std::wstring filled;
    for (;;) {
        const std::size_t percent = text.find(L'%');
        filled += text.substr(0, percent);
        if (percent == std::wstring_view::npos) {
            return filled;
        }
        text.remove_prefix(percent + 1);
        const std::size_t digits = leading_digits(text);
        if (digits == 0) {
            filled += L'%';
            continue;
        }
        if (subject.empty()) {
            return L"Windows error " + std::to_wstring(code);
        }
        filled += subject;
        text.remove_prefix(digits);
    }
}

} // namespace

std::string windows_error_message(unsigned long code, std::wstring_view subject) {
    constexpr std::size_t buffer_size = 512;
    std::array<wchar_t, buffer_size> buffer{};
    const DWORD length =
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                       buffer.data(), static_cast<DWORD>(buffer.size()), nullptr);
    std::wstring_view text(buffer.data(), length);
    while (!text.empty() && (text.back() == L'.' || text.back() == L'\r' || text.back() == L'\n' ||
                             text.back() == L' ')) {
        text.remove_suffix(1);
    }
    if (text.empty()) {
        return "Windows error " + std::to_string(code);
    }
    return utf8_from_wide(fill_inserts(text, subject, code), "a Windows error message");
}

void throw_last_error(std::string_view context, std::wstring_view subject) {
    const DWORD code = GetLastError();
    throw Error(std::string(context) + ": " + windows_error_message(code, subject));
}

void throw_last_error(std::string_view context) {
    throw_last_error(context, {});
}

} // namespace brace
