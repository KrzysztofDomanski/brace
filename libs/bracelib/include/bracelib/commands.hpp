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
// Configures the preset if needed, then builds everything or one member's targets (R9). Returns
// the exit code of the first child that fails.
[[nodiscard]] int run_build(Context& ctx, const BuildRequest& request);
// Builds an app member, or a library's example, and runs it with the given arguments (R10).
// Returns the program's exit code.
[[nodiscard]] int run_run(Context& ctx, const RunRequest& request);
// Builds, then runs ctest for the preset or the sanitizer's preset (R11). Returns ctest's exit
// code.
[[nodiscard]] int run_test(Context& ctx, const TestRequest& request);
// Deletes build/, or build/<profile>, never following links out of it (R16).
[[nodiscard]] int run_clean(Context& ctx, const CleanRequest& request);

} // namespace brace
