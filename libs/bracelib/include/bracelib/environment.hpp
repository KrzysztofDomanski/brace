#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace brace {

// Read access to environment variables, injected so tests do not depend on the real environment.
class Environment {
public:
    virtual ~Environment() = default;

    // The variable's value (possibly empty), or nothing when it is not set.
    [[nodiscard]] virtual std::optional<std::string> get(std::string_view name) const = 0;

protected:
    Environment() = default;
    Environment(const Environment&) = default;
    Environment(Environment&&) = default;
    Environment& operator=(const Environment&) = default;
    Environment& operator=(Environment&&) = default;
};

// brace's own process environment. Names and values are UTF-8; on Windows they are read as
// UTF-16 and names match without regard to case, as the OS does. A name containing `=` or a NUL
// is never set.
class SystemEnvironment final : public Environment {
public:
    [[nodiscard]] std::optional<std::string> get(std::string_view name) const override;
};

} // namespace brace
