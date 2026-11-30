#include "bracelib/capped_read.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <array>
#include <cstddef>
#include <fstream>
#include <ios>
#include <optional>
#include <string>

namespace brace {

namespace {

constexpr std::size_t chunk_bytes = std::size_t{16} * 1024;

[[noreturn]] void throw_unreadable(const std::filesystem::path& file) {
    throw Error("could not read " + generic_utf8_from_path(file) +
                "; check that it exists and is readable");
}

} // namespace

std::optional<std::string> read_capped(const std::filesystem::path& file, std::size_t max_bytes) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw_unreadable(file);
    }
    std::string text;
    std::array<char, chunk_bytes> chunk{};
    while (stream) {
        stream.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        text.append(chunk.data(), static_cast<std::size_t>(stream.gcount()));
        if (text.size() > max_bytes) {
            return std::nullopt;
        }
    }
    if (stream.bad()) {
        throw_unreadable(file);
    }
    return text;
}

} // namespace brace
