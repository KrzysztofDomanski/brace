#include "bracelib/console.hpp"

#include "bracelib/utf8.hpp"

#include <algorithm>
#include <cstddef>

namespace brace {

namespace {

constexpr std::string_view bold_green = "\x1b[1;32m";
constexpr std::string_view bold_yellow = "\x1b[1;33m";
constexpr std::string_view bold_red = "\x1b[1;31m";
constexpr std::string_view reset = "\x1b[0m";

constexpr std::size_t status_verb_width = 12;
constexpr std::string_view column_gap = "  ";

std::vector<std::vector<std::string>>
escape_cells(const std::vector<std::vector<std::string>>& rows) {
    std::vector<std::vector<std::string>> escaped;
    escaped.reserve(rows.size());
    for (const std::vector<std::string>& row : rows) {
        std::vector<std::string>& escaped_row = escaped.emplace_back();
        escaped_row.reserve(row.size());
        for (const std::string& cell : row) {
            escaped_row.push_back(escape_for_terminal(cell));
        }
    }
    return escaped;
}

std::vector<std::size_t> column_widths(const std::vector<std::vector<std::string>>& rows) {
    std::vector<std::size_t> widths;
    for (const std::vector<std::string>& row : rows) {
        widths.resize(std::max(widths.size(), row.size()));
        auto width = widths.begin();
        for (const std::string& cell : row) {
            *width = std::max(*width, cell.size());
            ++width;
        }
    }
    return widths;
}

// Pads every cell but the last to its column width, so lines carry no trailing spaces.
std::string format_row(const std::vector<std::string>& row,
                       const std::vector<std::size_t>& widths) {
    std::string line;
    std::string padding_before_cell;
    auto width = widths.begin();
    for (const std::string& cell : row) {
        line += padding_before_cell;
        line += cell;
        padding_before_cell = std::string(*width - cell.size(), ' ') + std::string(column_gap);
        ++width;
    }
    return line;
}

} // namespace

Console::Console(std::ostream& out, std::ostream& err, bool color, bool quiet)
    : out_(&out), err_(&err), color_(color), quiet_(quiet) {}

void Console::command(const Command& command) {
    if (quiet_) {
        return;
    }
    *err_ << "> " << escape_for_terminal(display_command(command)) << '\n';
}

void Console::status(std::string_view verb, std::string_view message) {
    const std::string shown_verb = escape_for_terminal(verb);
    if (shown_verb.size() < status_verb_width) {
        *err_ << std::string(status_verb_width - shown_verb.size(), ' ');
    }
    write_styled(*err_, bold_green, shown_verb);
    *err_ << ' ' << escape_for_terminal(message) << '\n';
}

void Console::info(std::string_view line) {
    *out_ << escape_for_terminal(line) << '\n';
}

void Console::warning(std::string_view message) {
    write_styled(*err_, bold_yellow, "warning");
    *err_ << ": " << escape_for_terminal(message) << '\n';
}

void Console::error(std::string_view message) {
    write_styled(*err_, bold_red, "error");
    *err_ << ": " << escape_for_terminal(message) << '\n';
}

void Console::table(const std::vector<std::vector<std::string>>& rows) {
    const std::vector<std::vector<std::string>> escaped_rows = escape_cells(rows);
    const std::vector<std::size_t> widths = column_widths(escaped_rows);
    for (const std::vector<std::string>& row : escaped_rows) {
        *out_ << format_row(row, widths) << '\n';
    }
}

void Console::write_styled(std::ostream& stream, std::string_view style,
                           std::string_view text) const {
    if (color_) {
        stream << style << text << reset;
    } else {
        stream << text;
    }
}

bool should_use_color(bool stderr_is_tty, const Environment& env) {
    return stderr_is_tty && !env.get("NO_COLOR").has_value();
}

} // namespace brace
