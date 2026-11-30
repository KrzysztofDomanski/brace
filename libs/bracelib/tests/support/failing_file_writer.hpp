#pragma once

#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/utf8.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace brace {

// Wraps another FileWriter and throws Error on the Nth call (1-based, counting every operation),
// so tests can check that a failure part way through rolls back what came before it. Rollback
// calls count too: with N = 3, a transaction of two directories and a file fails on the file
// write, and the two remove_empty_directory calls that follow are calls 4 and 5.
class FailingFileWriter final : public FileWriter {
public:
    FailingFileWriter(FileWriter& inner, int failing_call)
        : inner_(&inner), failing_call_(failing_call) {}

    void create_directory(const std::filesystem::path& path) override {
        count_call("create_directory", path);
        inner_->create_directory(path);
    }

    void write_new_file(const std::filesystem::path& path, std::string_view content) override {
        count_call("write_new_file", path);
        inner_->write_new_file(path, content);
    }

    void replace_file(const std::filesystem::path& path, std::string_view content) override {
        count_call("replace_file", path);
        inner_->replace_file(path, content);
    }

    void remove_file(const std::filesystem::path& path) override {
        count_call("remove_file", path);
        inner_->remove_file(path);
    }

    void remove_empty_directory(const std::filesystem::path& path) override {
        count_call("remove_empty_directory", path);
        inner_->remove_empty_directory(path);
    }

    [[nodiscard]] int calls() const noexcept { return calls_; }

private:
    void count_call(std::string_view operation, const std::filesystem::path& path) {
        ++calls_;
        if (calls_ == failing_call_) {
            throw Error("injected failure in " + std::string(operation) + " for " +
                        generic_utf8_from_path(path));
        }
    }

    FileWriter* inner_;
    int failing_call_;
    int calls_ = 0;
};

} // namespace brace
