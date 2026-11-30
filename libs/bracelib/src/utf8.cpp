#include "bracelib/utf8.hpp"

#include "bracelib/errors.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <system_error>

namespace brace {

namespace {

constexpr char32_t max_code_point = 0x10FFFF;
constexpr char32_t first_surrogate = 0xD800;
constexpr char32_t last_surrogate = 0xDFFF;

struct LeadByte {
    std::size_t length = 0; // 0 means the byte cannot start a sequence
    char32_t min_value = 0; // smallest code point allowed for this length (rejects overlong forms)
    char32_t payload = 0;   // value bits carried by the lead byte
};

LeadByte decode_lead_byte(std::uint8_t byte) noexcept {
    if (byte < 0x80) {
        return {.length = 1, .min_value = 0, .payload = byte};
    }
    if ((byte & 0xE0U) == 0xC0U) {
        return {.length = 2, .min_value = 0x80, .payload = byte & 0x1FU};
    }
    if ((byte & 0xF0U) == 0xE0U) {
        return {.length = 3, .min_value = 0x800, .payload = byte & 0x0FU};
    }
    if ((byte & 0xF8U) == 0xF0U) {
        return {.length = 4, .min_value = 0x10000, .payload = byte & 0x07U};
    }
    return {};
}

bool is_continuation_byte(std::uint8_t byte) noexcept {
    return (byte & 0xC0U) == 0x80U;
}

// Length of the valid sequence at the start of `rest` (not empty), or 0 if it is malformed,
// overlong, a surrogate or above U+10FFFF.
std::size_t valid_sequence_length(std::string_view rest) {
    const LeadByte lead = decode_lead_byte(static_cast<std::uint8_t>(rest.front()));
    if (lead.length == 0 || lead.length > rest.size()) {
        return 0;
    }
    char32_t value = lead.payload;
    for (const char continuation : rest.substr(1, lead.length - 1)) {
        const auto byte = static_cast<std::uint8_t>(continuation);
        if (!is_continuation_byte(byte)) {
            return 0;
        }
        value = (value << 6U) | (byte & 0x3FU);
    }
    const bool is_surrogate = value >= first_surrogate && value <= last_surrogate;
    if (value < lead.min_value || value > max_code_point || is_surrogate) {
        return 0;
    }
    return lead.length;
}

std::string string_from_u8(const std::u8string& text) {
    return {text.begin(), text.end()};
}

// On Windows, a file name with an unpaired UTF-16 surrogate cannot become UTF-8 and the standard
// library throws std::system_error; turn that into the one-line error the CLI prints. The Error is
// thrown after the handler ends because clang's AddressSanitizer on Windows aborts the process
// when an exception is thrown from inside a catch block.
template <typename Conversion>
std::string convert_to_utf8(Conversion conversion) {
    std::u8string converted;
    bool is_unicode = true;
    try {
        converted = conversion();
    } catch (const std::system_error&) {
        is_unicode = false;
    }
    if (!is_unicode) {
        throw Error("a file or folder name is not valid Unicode; rename it");
    }
    return string_from_u8(converted);
}

constexpr std::uint8_t first_printable = 0x20;
constexpr std::uint8_t delete_character = 0x7F;
constexpr char ascii_case_offset = 'a' - 'A';
constexpr std::string_view ellipsis = "...";
// C1 controls U+0080 to U+009F are encoded as C2 80 to C2 9F.
constexpr std::uint8_t c1_lead_byte = 0xC2;
constexpr std::uint8_t last_c1_second_byte = 0x9F;

bool is_c1_control(std::string_view sequence) noexcept {
    return sequence.size() == 2 && static_cast<std::uint8_t>(sequence.front()) == c1_lead_byte &&
           static_cast<std::uint8_t>(sequence.at(1)) <= last_c1_second_byte;
}

std::string hex_escape(std::uint8_t byte) {
    constexpr std::string_view digits = "0123456789abcdef";
    constexpr unsigned nibble_bits = 4;
    constexpr unsigned nibble_mask = 0x0F;
    return {'\\', 'x', digits.at(byte >> nibble_bits), digits.at(byte & nibble_mask)};
}

std::string escape_control_byte(std::uint8_t byte) {
    switch (byte) {
    case '\n':
        return R"(\n)";
    case '\r':
        return R"(\r)";
    case '\t':
        return R"(\t)";
    default:
        return hex_escape(byte);
    }
}

} // namespace

bool is_valid_utf8(std::string_view text) {
    while (!text.empty()) {
        const std::size_t length = valid_sequence_length(text);
        if (length == 0) {
            return false;
        }
        text.remove_prefix(length);
    }
    return true;
}

std::filesystem::path path_from_utf8(std::string_view text) {
    if (!is_valid_utf8(text)) {
        throw Error("a path is not valid UTF-8; use only UTF-8 file and folder names");
    }
    // The OS would cut the path short at a NUL, so it would name a different file.
    if (text.find('\0') != std::string_view::npos) {
        throw Error("a path contains a NUL character; remove it");
    }
    return {std::u8string(text.begin(), text.end())};
}

std::string utf8_from_path(const std::filesystem::path& path) {
    return convert_to_utf8([&] { return path.u8string(); });
}

std::string generic_utf8_from_path(const std::filesystem::path& path) {
    return convert_to_utf8([&] { return path.generic_u8string(); });
}

std::string escape_for_terminal(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    while (!text.empty()) {
        const std::size_t length = valid_sequence_length(text);
        const auto first_byte = static_cast<std::uint8_t>(text.front());
        if (length == 0) {
            escaped += hex_escape(first_byte);
            text.remove_prefix(1);
            continue;
        }
        const std::string_view sequence = text.substr(0, length);
        if (length == 1 && is_ascii_control(text.front())) {
            escaped += escape_control_byte(first_byte);
        } else if (is_c1_control(sequence)) {
            escaped += hex_escape(first_byte);
            escaped += hex_escape(static_cast<std::uint8_t>(sequence.at(1)));
        } else {
            escaped += sequence;
        }
        text.remove_prefix(length);
    }
    return escaped;
}

bool is_ascii_control(char c) noexcept {
    const auto byte = static_cast<std::uint8_t>(c);
    return byte < first_printable || byte == delete_character;
}

char to_lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ascii_case_offset) : c;
}

std::string lower_ascii(std::string_view text) {
    std::string lowered(text);
    std::ranges::transform(lowered, lowered.begin(), to_lower_ascii);
    return lowered;
}

std::string shorten_utf8(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    // text[length] is the first byte left out; while it continues a character, that character
    // started inside the kept part and has to go too.
    std::size_t length = max_bytes;
    while (length > 0 && is_continuation_byte(static_cast<std::uint8_t>(text.at(length)))) {
        --length;
    }
    return std::string(text.substr(0, length)) + std::string(ellipsis);
}

std::string quoted_excerpt(std::string_view text, std::size_t max_bytes) {
    return "`" + shorten_utf8(text, max_bytes) + "`";
}

std::string comma_separated(const std::vector<std::string>& items) {
    std::string joined;
    for (const std::string& item : items) {
        if (!joined.empty()) {
            joined += ", ";
        }
        joined += item;
    }
    return joined;
}

} // namespace brace
