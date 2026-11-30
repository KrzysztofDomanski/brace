// brace's own repo uses the files it generates. These tests fail when one side changes without the
// other: edit libs/bracelib/templates/workspace and the repo root file together.

#include "bracelib/generator.hpp"
#include "bracelib/member.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace brace {
namespace {

std::string read_repo_file(std::string_view relative) {
    std::ifstream in(std::filesystem::path(BRACE_SOURCE_DIR) / relative, std::ios::binary);
    if (!in) {
        ADD_FAILURE() << "cannot read " << relative << " from " << BRACE_SOURCE_DIR;
        return {};
    }
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    // Templates are embedded without carriage returns, so a CRLF checkout must compare equal too.
    std::erase(text, '\r');
    return text;
}

std::string rendered_for_brace(std::string_view relative) {
    const Member brace_app{
        .name = "brace", .kind = MemberKind::app, .path = "apps/brace", .deps = {}};
    const FileSet files = generate_workspace({.name = "brace"}, brace_app);
    const auto found = std::ranges::find_if(files, [&](const GeneratedFile& file) {
        return file.relative_path.generic_string() == relative;
    });
    if (found == files.end()) {
        ADD_FAILURE() << "the workspace templates do not produce " << relative;
        return {};
    }
    return found->content;
}

class TemplateDrift : public testing::TestWithParam<std::string_view> {};

TEST_P(TemplateDrift, RenderedFileMatchesTheRepoRootFile) {
    const std::string_view relative = GetParam();

    const std::string rendered = rendered_for_brace(relative);

    EXPECT_EQ(rendered, read_repo_file(relative));
}

INSTANTIATE_TEST_SUITE_P(SharedFiles, TemplateDrift,
                         testing::Values("cmake/CompilerWarnings.cmake", "cmake/Sanitizers.cmake",
                                         "cmake/Coverage.cmake", "cmake/BraceMember.cmake",
                                         "CMakePresets.json", ".clang-format", ".clang-tidy",
                                         ".editorconfig"));

} // namespace
} // namespace brace
