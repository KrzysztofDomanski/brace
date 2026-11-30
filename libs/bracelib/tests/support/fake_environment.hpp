#pragma once

#include "bracelib/environment.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace brace {

// An Environment holding only the variables a test sets.
class FakeEnvironment final : public Environment {
public:
    void set(std::string name, std::string value) {
        variables_.insert_or_assign(std::move(name), std::move(value));
    }

    [[nodiscard]] std::optional<std::string> get(std::string_view name) const override {
        const auto found = variables_.find(name);
        if (found == variables_.end()) {
            return std::nullopt;
        }
        return found->second;
    }

private:
    std::map<std::string, std::string, std::less<>> variables_;
};

} // namespace brace
