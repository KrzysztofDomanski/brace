#pragma once

#include "bracelib/tools.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace brace {

// A ToolFinder that knows only the tools a test adds.
class FakeToolFinder final : public ToolFinder {
public:
    void add(std::string name, std::filesystem::path path) {
        tools_.insert_or_assign(std::move(name), std::move(path));
    }

    [[nodiscard]] std::optional<std::filesystem::path> find(std::string_view name) const override {
        const auto found = tools_.find(name);
        if (found == tools_.end()) {
            return std::nullopt;
        }
        return found->second;
    }

private:
    std::map<std::string, std::filesystem::path, std::less<>> tools_;
};

} // namespace brace
