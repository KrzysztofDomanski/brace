#include "bracelib/file_writer.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

namespace brace {

namespace {

std::string shown(const std::filesystem::path& path) {
    return generic_utf8_from_path(path);
}

// System messages may end in a period or a line break; brace messages go on after them.
std::string describe(const std::error_code& error) {
    std::string message = error.message();
    while (!message.empty() && (message.back() == '.' || message.back() == '\n' ||
                                message.back() == '\r' || message.back() == ' ')) {
        message.pop_back();
    }
    return message;
}

// Links are not followed.
std::filesystem::file_status status_at(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::symlink_status(path, error);
    if (error && status.type() != std::filesystem::file_type::not_found) {
        throw Error("could not inspect " + shown(path) + ": " + describe(error));
    }
    return status;
}

std::filesystem::file_type file_type_at(const std::filesystem::path& path) {
    return status_at(path).type();
}

// A random suffix, so another process cannot predict the name and plant a link there first.
std::filesystem::path temporary_sibling(const std::filesystem::path& path) {
    std::random_device seed;
    std::uniform_int_distribution<std::uint64_t> distribution;
    constexpr std::string_view hex_digits = "0123456789abcdef";
    constexpr int digit_count = 16;
    constexpr int bits_per_digit = 4;
    constexpr std::uint64_t digit_mask = 0xf;
    const std::uint64_t value = distribution(seed);
    std::string suffix = ".brace-tmp-";
    for (int digit = digit_count - 1; digit >= 0; --digit) {
        suffix += hex_digits.at((value >> (digit * bits_per_digit)) & digit_mask);
    }
    std::filesystem::path name = path.filename();
    name += path_from_utf8(suffix);
    return path.parent_path() / name;
}

} // namespace

void DiskFileWriter::create_directory(const std::filesystem::path& path) {
    std::error_code error;
    const bool created = std::filesystem::create_directory(path, error);
    if (error) {
        throw Error("could not create folder " + shown(path) + ": " + describe(error));
    }
    if (!created) {
        throw Error("could not create folder " + shown(path) + ": it already exists");
    }
}

void DiskFileWriter::replace_file(const std::filesystem::path& path, std::string_view content) {
    const std::filesystem::file_status original = status_at(path);
    // A link would become a plain file holding its target's text; refusing keeps it as the user
    // made it. A missing file is fine: rollback may have to put back one that someone removed.
    if (original.type() != std::filesystem::file_type::regular &&
        original.type() != std::filesystem::file_type::not_found) {
        throw Error("could not replace " + shown(path) +
                    ": it is a link or not a regular file; replace it with a regular file");
    }
    const std::filesystem::path temporary = temporary_sibling(path);
    write_new_file(temporary, content);
    std::error_code error;
    // The new file would otherwise get the default mode, so a CMakeLists.txt or brace.toml kept
    // private with 0600 would become readable by others. On Windows this keeps the read-only
    // attribute only.
    if (original.type() == std::filesystem::file_type::regular) {
        std::filesystem::permissions(temporary, original.permissions(),
                                     std::filesystem::perm_options::replace, error);
    }
    if (!error) {
        std::filesystem::rename(temporary, path, error);
    }
    if (!error) {
        return;
    }
    std::string message = "could not replace " + shown(path) + ": " + describe(error);
    std::error_code cleanup_error;
    std::filesystem::remove(temporary, cleanup_error);
    if (cleanup_error) {
        message += "; also could not remove the temporary file " + shown(temporary);
    }
    throw Error(message);
}

void DiskFileWriter::remove_file(const std::filesystem::path& path) {
    const std::filesystem::file_type type = file_type_at(path);
    if (type == std::filesystem::file_type::not_found) {
        return;
    }
    if (type == std::filesystem::file_type::directory) {
        throw Error("could not remove " + shown(path) + ": it is a folder, not a file");
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw Error("could not remove " + shown(path) + ": " + describe(error));
    }
}

void DiskFileWriter::remove_empty_directory(const std::filesystem::path& path) {
    const std::filesystem::file_type type = file_type_at(path);
    if (type == std::filesystem::file_type::not_found) {
        return;
    }
    // symlink_status reports links and Windows junctions as their own types, so a link to a
    // folder is refused here instead of being followed.
    if (type != std::filesystem::file_type::directory) {
        throw Error("could not remove folder " + shown(path) + ": it is not a plain folder");
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw Error("could not remove folder " + shown(path) + ": " + describe(error));
    }
}

} // namespace brace
