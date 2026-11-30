#pragma once

#include "bracelib/console.hpp"

#include <sstream>
#include <string>

namespace brace {

struct ConsoleOptions {
    bool color = false;
    bool quiet = false;
};

// A Console writing to string streams, so tests can assert on exactly what a command printed.
class StringStreamConsole final {
public:
    StringStreamConsole() : StringStreamConsole(ConsoleOptions{}) {}
    explicit StringStreamConsole(ConsoleOptions options)
        : console_(out_, err_, options.color, options.quiet) {}

    StringStreamConsole(const StringStreamConsole&) = delete;
    StringStreamConsole(StringStreamConsole&&) = delete;
    StringStreamConsole& operator=(const StringStreamConsole&) = delete;
    StringStreamConsole& operator=(StringStreamConsole&&) = delete;
    ~StringStreamConsole() = default;

    [[nodiscard]] Console& console() noexcept { return console_; }
    [[nodiscard]] std::string out() const { return out_.str(); }
    [[nodiscard]] std::string err() const { return err_.str(); }

private:
    // Declared before console_, which holds pointers to them.
    std::ostringstream out_;
    std::ostringstream err_;
    Console console_;
};

} // namespace brace
