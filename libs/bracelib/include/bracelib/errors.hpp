#pragma once

#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace brace {

// A failure brace detected itself. The CLI prints it as one `error:` line and exits 1.
class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Bad input the user typed (a name, an option value). The CLI exits 2.
class UsageError final : public Error {
public:
    using Error::Error;
};

// A place in a file. Line 0 means the problem is with the file as a whole.
struct SourceLocation {
    std::filesystem::path file;
    std::size_t line = 0;
};

// "<file>:<line>", or "<file>" when the line is unknown. Forward slashes on every platform.
[[nodiscard]] std::string format_location(const SourceLocation& location);

// A problem in a brace.toml, reported as "<file>:<line>: <message>".
class ManifestError final : public Error {
public:
    ManifestError(const SourceLocation& location, std::string_view message);
};

} // namespace brace
