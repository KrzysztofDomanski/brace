#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/utf8.hpp"

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <string>
#include <system_error>

namespace brace {

namespace {

// Read and write permission for everyone, narrowed by the umask as for any new file.
constexpr mode_t new_file_mode = 0666;

std::string system_message(int code) {
    return std::generic_category().message(code);
}

// `code` is the errno of the failed write or close, saved before unlink can change errno. The
// descriptor is already closed.
[[noreturn]] void remove_and_throw(const std::filesystem::path& path, int code) {
    std::string message =
        "could not write " + generic_utf8_from_path(path) + ": " + system_message(code);
    if (::unlink(path.c_str()) != 0) {
        message += "; also could not remove the partly written file";
    }
    throw Error(message);
}

} // namespace

void DiskFileWriter::write_new_file(const std::filesystem::path& path, std::string_view content) {
    // O_EXCL with O_CREAT fails when anything exists at the path, a dangling symbolic link
    // included, so nothing planted there is written through.
    constexpr int flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open() is variadic only for the mode.
    const int descriptor = ::open(path.c_str(), flags, new_file_mode);
    if (descriptor < 0) {
        const int code = errno;
        throw Error("could not create " + generic_utf8_from_path(path) + ": " +
                    system_message(code));
    }
    while (!content.empty()) {
        const ssize_t written = ::write(descriptor, content.data(), content.size());
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            const int code = written < 0 ? errno : EIO;
            ::close(descriptor);
            remove_and_throw(path, code);
        }
        content.remove_prefix(static_cast<std::size_t>(written));
    }
    // close can report a write error that was deferred, for example on a network file system.
    if (::close(descriptor) != 0) {
        remove_and_throw(path, errno);
    }
}

} // namespace brace
