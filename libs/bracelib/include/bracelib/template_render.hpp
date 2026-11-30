#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace brace {

// Template variables by key, e.g. {"NAME", "my-lib"}.
using TemplateVars = std::map<std::string, std::string, std::less<>>;

// Replaces every @@KEY@@ (KEY is [A-Z][A-Z0-9_]*) with the value of KEY. A line holding nothing
// but one @@KEY@@ whose value is empty is removed together with its newline, so optional lines
// leave no gap. Throws Error naming the line for an unknown key or an "@@" that does not start a
// valid @@KEY@@; both are bugs in brace's templates.
[[nodiscard]] std::string render_template(std::string_view text, const TemplateVars& vars);

// Renders a template's path relative to its set, e.g. "include/@@NAME@@/@@NAME@@.hpp". A segment
// written with a leading "dot-" gets a leading "." instead ("dot-gitignore" -> ".gitignore");
// this is decided before rendering, so a member named "dot-net" keeps its name. Throws Error when
// a segment renders empty, to "." or "..", or contains a path separator or ':'.
[[nodiscard]] std::filesystem::path render_template_path(std::string_view relative,
                                                         const TemplateVars& vars);

} // namespace brace
