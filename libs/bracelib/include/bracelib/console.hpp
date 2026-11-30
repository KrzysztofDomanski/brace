#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/process.hpp"

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace brace {

// All user-facing output. Like cargo, progress and diagnostics go to `err` so `out` carries only
// results (plain lines and tables), and a program started by `brace run` owns stdout.
// Every string passed in goes through escape_for_terminal, since names, paths and manifest values
// can come from an untrusted checkout; only Console's own colour codes and line ends reach the
// terminal as control characters.
class Console final {
public:
    Console(std::ostream& out, std::ostream& err, bool color, bool quiet);

    // "> cmake --build --preset dev" on err before a child process runs; hidden when quiet.
    void command(const Command& command);
    // A cargo-style result line on err: the verb right-aligned to 12 columns, in bold green.
    void status(std::string_view verb, std::string_view message);
    // A plain line on out.
    void info(std::string_view line);
    // "warning: <message>" on err, the prefix in yellow.
    void warning(std::string_view message);
    // "error: <message>" on err, the prefix in red. Shown even when quiet.
    void error(std::string_view message);
    // Rows on out with left-aligned columns separated by two spaces.
    void table(const std::vector<std::vector<std::string>>& rows);

private:
    void write_styled(std::ostream& stream, std::string_view style, std::string_view text) const;

    std::ostream* out_;
    std::ostream* err_;
    bool color_;
    bool quiet_;
};

// Colour only when stderr, where all coloured output goes, is a terminal and NO_COLOR is not set
// (to any value, even empty).
[[nodiscard]] bool should_use_color(bool stderr_is_tty, const Environment& env);

} // namespace brace
