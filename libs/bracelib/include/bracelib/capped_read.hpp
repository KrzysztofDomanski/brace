#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace brace {

// The whole file read in binary mode, or nothing when it is larger than `max_bytes`. Reading in
// chunks stops at the cap even when the reported size is wrong or the file grows, so a device or
// a huge file cannot make brace read without end. It opens what a link points to: callers check
// the file type first. Throws Error when the file cannot be opened or read.
[[nodiscard]] std::optional<std::string> read_capped(const std::filesystem::path& file,
                                                     std::size_t max_bytes);

} // namespace brace
