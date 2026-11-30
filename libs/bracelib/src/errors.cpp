#include "bracelib/errors.hpp"

#include "bracelib/utf8.hpp"

#include <string>
#include <string_view>
#include <system_error>

namespace brace {

std::string format_location(const SourceLocation& location) {
    std::string text = generic_utf8_from_path(location.file);
    if (location.line > 0) {
        text += ':';
        text += std::to_string(location.line);
    }
    return text;
}

std::string describe_system_error(const std::error_code& error) {
    std::string message = error.message();
    while (!message.empty() && (message.back() == '.' || message.back() == '\n' ||
                                message.back() == '\r' || message.back() == ' ')) {
        message.pop_back();
    }
    return message;
}

ManifestError::ManifestError(const SourceLocation& location, std::string_view message)
    : Error(format_location(location) + ": " + std::string(message)) {}

} // namespace brace
