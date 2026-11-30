#include "@@NAME@@/greet.hpp"

#include <string>
#include <string_view>

namespace @@NAME_ID@@ {

std::string greet(std::string_view name) {
    return "Hello from " + std::string(name) + "!";
}

} // namespace @@NAME_ID@@
