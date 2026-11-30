#include "bracelib/errors.hpp"

#include "bracelib/utf8.hpp"

namespace brace {

std::string format_location(const SourceLocation& location) {
    std::string text = generic_utf8_from_path(location.file);
    if (location.line > 0) {
        text += ':';
        text += std::to_string(location.line);
    }
    return text;
}

ManifestError::ManifestError(const SourceLocation& location, std::string_view message)
    : Error(format_location(location) + ": " + std::string(message)) {}

} // namespace brace
