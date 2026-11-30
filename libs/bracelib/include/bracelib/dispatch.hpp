#pragma once

#include "bracelib/context.hpp"
#include "bracelib/requests.hpp"

namespace brace {

// Runs the command the request is for and returns the process exit code. Errors brace detects
// are thrown (Error, UsageError) for the CLI to print.
[[nodiscard]] int dispatch(Context& ctx, const Request& request);

} // namespace brace
