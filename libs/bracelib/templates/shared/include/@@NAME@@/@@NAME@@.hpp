#pragma once

#include "@@NAME@@/@@NAME_ID@@_export.hpp"

namespace @@NAME_ID@@ {

// Symbols are hidden by default. Mark each declaration that code outside the library uses with
// the export macro from the generated header, as below.

// The sum of two integers. A starting point to replace with the library's own API.
[[nodiscard]]
@@NAME_UPPER@@_EXPORT int add(int lhs, int rhs);

} // namespace @@NAME_ID@@
