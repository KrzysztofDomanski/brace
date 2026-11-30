#pragma once

#include <span>
#include <string_view>

namespace brace {

// One file from libs/bracelib/templates, compiled into the binary.
struct EmbeddedFile {
    std::string_view path;    // relative to templates/, forward slashes, e.g. "app/src/main.cpp"
    std::string_view content; // the file's bytes with carriage returns removed
};

// Every template file, sorted by path. The data lives in a .cpp that
// libs/bracelib/cmake/EmbedTemplates.cmake generates at build time.
[[nodiscard]] std::span<const EmbeddedFile> embedded_templates() noexcept;

} // namespace brace
