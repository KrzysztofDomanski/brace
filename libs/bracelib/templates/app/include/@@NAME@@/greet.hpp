#pragma once

#include <string>
#include <string_view>

namespace @@NAME_ID@@ {

// The line the app prints: "Hello from <name>!".
[[nodiscard]] std::string greet(std::string_view name);

} // namespace @@NAME_ID@@
