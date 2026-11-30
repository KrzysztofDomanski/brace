#pragma once

#include <string>
#include <string_view>

namespace brace {

// The text of a Win32 error code, without the trailing period and line break Windows adds. The
// subject, usually a file path, fills any insert marker in the system text.
[[nodiscard]] std::string windows_error_message(unsigned long code, std::wstring_view subject);

// Throws Error "<context>: <system text>" for GetLastError(), read first, before anything else
// can overwrite it.
[[noreturn]] void throw_last_error(std::string_view context, std::wstring_view subject);
[[noreturn]] void throw_last_error(std::string_view context);

} // namespace brace
