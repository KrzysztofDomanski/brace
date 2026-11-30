#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/utf8.hpp"
#include "unique_handle.hpp"
#include "windows_error.hpp"

#include <windows.h>

#include <cstddef>
#include <string>

namespace brace {

namespace {

// WriteFile takes a DWORD length, so large contents go in pieces.
constexpr std::size_t max_write_bytes = std::size_t{1} << 30U;

// `code` is the error of the failed write, read before the cleanup calls overwrite it.
[[noreturn]] void remove_and_throw(UniqueHandle& file, const std::filesystem::path& path,
                                   DWORD code) {
    std::string message =
        "could not write " + generic_utf8_from_path(path) + ": " + windows_error_message(code, {});
    file.reset();
    if (DeleteFileW(path.c_str()) == 0) {
        message += "; also could not remove the partly written file";
    }
    throw Error(message);
}

// Without long path support (brace.exe asks for it in its manifest, but Windows grants it only
// when LongPathsEnabled is set) a path of MAX_PATH characters or more fails with a "not found"
// error that does not say why.
std::string long_path_hint(const std::filesystem::path& path, DWORD code) {
    const bool length_error = code == ERROR_PATH_NOT_FOUND || code == ERROR_FILENAME_EXCED_RANGE ||
                              code == ERROR_INVALID_NAME;
    if (!length_error || path.native().size() < MAX_PATH) {
        return {};
    }
    return "; the path has " + std::to_string(path.native().size()) +
           " characters, more than the " + std::to_string(MAX_PATH - 1) +
           " Windows allows unless long paths are enabled, so choose a shorter folder or name";
}

} // namespace

void DiskFileWriter::write_new_file(const std::filesystem::path& path, std::string_view content) {
    // CREATE_NEW fails when anything exists at the path. FILE_FLAG_OPEN_REPARSE_POINT makes that
    // check apply to a symbolic link itself, even a dangling one, instead of to its target.
    HANDLE raw = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        throw Error("could not create " + generic_utf8_from_path(path) + ": " +
                    windows_error_message(code, path.native()) + long_path_hint(path, code));
    }
    UniqueHandle file(raw);
    while (!content.empty()) {
        const std::size_t chunk =
            content.size() < max_write_bytes ? content.size() : max_write_bytes;
        DWORD written = 0;
        if (WriteFile(file.get(), content.data(), static_cast<DWORD>(chunk), &written, nullptr) ==
            0) {
            remove_and_throw(file, path, GetLastError());
        }
        // A successful call that wrote nothing leaves no error code of its own.
        if (written == 0) {
            remove_and_throw(file, path, ERROR_WRITE_FAULT);
        }
        content.remove_prefix(written);
    }
}

} // namespace brace
