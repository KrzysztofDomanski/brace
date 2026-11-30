#pragma once

#include <cstdint>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace brace {

// A fresh, empty folder under the system temp directory, removed with everything in it when the
// TempDir goes out of scope. The only place unit tests may touch the disk.
class TempDir final {
public:
    TempDir() : path_(create_unique_directory()) {}

    TempDir(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    ~TempDir() {
        // A failed cleanup must not fail or abort the test that used the folder.
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    static std::filesystem::path create_unique_directory() {
        constexpr int max_attempts = 100;
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        std::random_device seed;
        std::mt19937_64 generator{seed()};
        for (int attempt = 0; attempt < max_attempts; ++attempt) {
            const std::filesystem::path candidate =
                base / ("brace-test-" + std::to_string(generator()));
            if (std::filesystem::create_directory(candidate)) {
                return candidate;
            }
        }
        throw std::runtime_error("could not create a unique temporary directory");
    }

    std::filesystem::path path_;
};

} // namespace brace
