#pragma once

#include "bracelib/context.hpp"
#include "bracelib/requests.hpp"

namespace brace {

// One function per command. Each returns the exit code and throws Error or UsageError for
// failures brace detects before or while doing its work.

// Creates a workspace in a new or empty folder with one member (R2).
[[nodiscard]] int run_new(Context& ctx, const NewRequest& request);
// Creates a workspace in an existing folder, keeping what is already there (R3).
[[nodiscard]] int run_init(Context& ctx, const InitRequest& request);
// Adds a member to the workspace around the current folder (R7).
[[nodiscard]] int run_add(Context& ctx, const AddRequest& request);

} // namespace brace
