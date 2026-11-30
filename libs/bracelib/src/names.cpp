#include "bracelib/names.hpp"

#include "bracelib/errors.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace brace {

namespace {

// C++20 keywords and alternative tokens, plus `std` (design D3): none can be a namespace name.
constexpr auto reserved_identifiers = std::to_array<std::string_view>({
    "alignas",       "alignof",     "and",
    "and_eq",        "asm",         "auto",
    "bitand",        "bitor",       "bool",
    "break",         "case",        "catch",
    "char",          "char8_t",     "char16_t",
    "char32_t",      "class",       "compl",
    "concept",       "const",       "consteval",
    "constexpr",     "constinit",   "const_cast",
    "continue",      "co_await",    "co_return",
    "co_yield",      "decltype",    "default",
    "delete",        "do",          "double",
    "dynamic_cast",  "else",        "enum",
    "explicit",      "export",      "extern",
    "false",         "float",       "for",
    "friend",        "goto",        "if",
    "inline",        "int",         "long",
    "mutable",       "namespace",   "new",
    "noexcept",      "not",         "not_eq",
    "nullptr",       "operator",    "or",
    "or_eq",         "private",     "protected",
    "public",        "register",    "reinterpret_cast",
    "requires",      "return",      "short",
    "signed",        "sizeof",      "static",
    "static_assert", "static_cast", "struct",
    "switch",        "template",    "this",
    "thread_local",  "throw",       "true",
    "try",           "typedef",     "typeid",
    "typename",      "union",       "unsigned",
    "using",         "virtual",     "void",
    "volatile",      "wchar_t",     "while",
    "xor",           "xor_eq",      "std",
});

// Targets CMake, CTest and GoogleTest can create in a generated workspace (all_build, run_tests
// and zero_check come from the Visual Studio generators). Lower case: compared ignoring case (D3).
constexpr auto reserved_targets = std::to_array<std::string_view>({
    "all",
    "all_build",
    "clean",
    "edit_cache",
    "gmock",
    "gmock_main",
    "gtest",
    "gtest_main",
    "help",
    "install",
    "list_install_components",
    "package",
    "package_source",
    "rebuild_cache",
    "run_tests",
    "test",
    "zero_check",
});

// Windows maps these names to devices in every folder and with any case, so a member folder or
// file with one of them cannot be created there, nor checked out from another platform.
constexpr auto windows_device_names = std::to_array<std::string_view>({
    "aux",  "con",  "nul",  "prn",  "com0", "com1", "com2", "com3", "com4", "com5", "com6", "com7",
    "com8", "com9", "lpt0", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
});

// include(CTest) adds dashboard targets such as `Nightly` and `ExperimentalBuild`.
constexpr auto dashboard_modes =
    std::to_array<std::string_view>({"continuous", "experimental", "nightly"});
constexpr auto dashboard_steps = std::to_array<std::string_view>({
    "",
    "start",
    "update",
    "configure",
    "build",
    "test",
    "coverage",
    "memcheck",
    "submit",
    "memorycheck",
});

constexpr char ascii_case_offset = 'a' - 'A';

char to_lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ascii_case_offset) : c;
}

char to_upper_ascii(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - ascii_case_offset) : c;
}

bool is_ascii_letter(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool is_name_character(char c) noexcept {
    return is_ascii_letter(c) || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool matches_name_pattern(std::string_view name) noexcept {
    return !name.empty() && is_ascii_letter(name.front()) &&
           std::ranges::all_of(name, is_name_character);
}

std::string lower_ascii(std::string_view text) {
    std::string lowered(text);
    std::ranges::transform(lowered, lowered.begin(), to_lower_ascii);
    return lowered;
}

template <std::size_t Size>
bool contains(const std::array<std::string_view, Size>& list, std::string_view value) noexcept {
    return std::ranges::find(list, value) != list.end();
}

bool is_dashboard_target(std::string_view lowered) noexcept {
    return std::ranges::any_of(dashboard_modes, [&](std::string_view mode) {
        return lowered.starts_with(mode) && contains(dashboard_steps, lowered.substr(mode.size()));
    });
}

bool is_reserved_target(std::string_view name) {
    const std::string lowered = lower_ascii(name);
    return contains(reserved_targets, lowered) || is_dashboard_target(lowered);
}

bool is_windows_device_name(std::string_view name) {
    return contains(windows_device_names, lower_ascii(name));
}

std::string in_backticks(std::string_view text) {
    return "`" + std::string(text) + "`";
}

// Echoes at most max_name_length characters of a rejected name, so a huge argument or manifest
// value does not flood the error line.
std::string shown_name(std::string_view name) {
    if (name.size() <= max_name_length) {
        return in_backticks(name);
    }
    return in_backticks(name.substr(0, max_name_length)) + "...";
}

} // namespace

void validate_name(std::string_view name, std::string_view what) {
    const std::string subject = std::string(what) + " " + shown_name(name);
    if (name.empty()) {
        throw UsageError(std::string(what) + " must not be empty");
    }
    if (name.size() > max_name_length) {
        throw UsageError(subject + " is " + std::to_string(name.size()) +
                         " characters long; use at most " + std::to_string(max_name_length));
    }
    if (!matches_name_pattern(name)) {
        throw UsageError(subject +
                         " is not valid; start with a letter and use only letters, digits, "
                         "`_` and `-`");
    }
    // A trailing separator turns into `__` in derived names such as `core__tests` (D3).
    if (name.back() == '-' || name.back() == '_') {
        throw UsageError(subject + " ends with " + in_backticks(name.substr(name.size() - 1)) +
                         "; end it with a letter or digit");
    }
    const std::string identifier = cpp_identifier(name);
    if (identifier.find("__") != std::string::npos) {
        throw UsageError(subject + " becomes the C++ identifier " + in_backticks(identifier) +
                         ", and C++ reserves names containing `__`; use single separators");
    }
    if (contains(reserved_identifiers, identifier)) {
        std::string message = subject + " is reserved in C++";
        if (identifier != name) {
            message += " (as " + in_backticks(identifier) + ")";
        }
        throw UsageError(message + "; choose another name");
    }
    // Generated code puts each member in `namespace <name>`, and an app defines `int main()`.
    if (identifier == "main") {
        throw UsageError(subject + " would become a namespace that clashes with the `main` " +
                         "function; choose another name");
    }
    if (is_reserved_target(name)) {
        throw UsageError(subject + " is a target name CMake or GoogleTest already uses; " +
                         "choose another name");
    }
    if (is_windows_device_name(name)) {
        throw UsageError(subject + " is a reserved device name on Windows; choose another name");
    }
}

std::string cpp_identifier(std::string_view name) {
    std::string identifier(name);
    std::ranges::replace(identifier, '-', '_');
    return identifier;
}

std::string macro_prefix(std::string_view name) {
    std::string prefix = cpp_identifier(name);
    std::ranges::transform(prefix, prefix.begin(), to_upper_ascii);
    return prefix;
}

} // namespace brace
