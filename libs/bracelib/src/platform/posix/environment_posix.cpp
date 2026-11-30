#include "bracelib/environment.hpp"
#include "process_environment.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace brace {

// Walks the environment block rather than calling getenv, which POSIX does not require to be
// thread-safe (clang-tidy's concurrency-mt-unsafe rejects it). brace never changes its own
// environment, so the block cannot change while it is read.
std::optional<std::string> SystemEnvironment::get(std::string_view name) const {
    if (name.empty() || name.find_first_of(std::string_view("=\0", 2)) != std::string_view::npos) {
        return std::nullopt;
    }
    for (const std::string_view entry : process_environment()) {
        if (variable_name(entry) == name && entry.size() > name.size()) {
            return std::string(entry.substr(name.size() + 1));
        }
    }
    return std::nullopt;
}

} // namespace brace
