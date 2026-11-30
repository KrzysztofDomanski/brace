#pragma once

#include <string>
#include <string_view>

namespace brace {

// Conversions between brace's UTF-8 strings and the UTF-16 strings Win32 functions take.
// `what` names the text in the error, e.g. "an argument for `cmake`".

// Throws Error "<what> is not valid UTF-8" when the text cannot be converted.
[[nodiscard]] std::wstring wide_from_utf8(std::string_view text, std::string_view what);

// Throws Error "<what> is not valid Unicode" when the text holds an unpaired surrogate.
[[nodiscard]] std::string utf8_from_wide(std::wstring_view text, std::string_view what);

} // namespace brace
