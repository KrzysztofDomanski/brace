#include "bracelib/errors.hpp"
#include "bracelib/template_render.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace brace {
namespace {

const TemplateVars vars{
    {"NAME", "my-lib"},
    {"NAME_ID", "my_lib"},
    {"EMPTY", ""},
};

std::string error_message(const std::string& text) {
    try {
        static_cast<void>(render_template(text, vars));
    } catch (const Error& error) {
        return error.what();
    }
    return "no error";
}

TEST(RenderTemplate, ReplacesEveryVariable) {
    const std::string text = "#include \"@@NAME@@/@@NAME@@.hpp\"\nnamespace @@NAME_ID@@ {}\n";

    const std::string rendered = render_template(text, vars);

    EXPECT_EQ(rendered, "#include \"my-lib/my-lib.hpp\"\nnamespace my_lib {}\n");
}

TEST(RenderTemplate, RemovesALineHoldingOnlyAnEmptyVariable) {
    const std::string text = "brace_add_app(demo)\n@@EMPTY@@\n\nif(BUILD_TESTING)\n";

    const std::string rendered = render_template(text, vars);

    EXPECT_EQ(rendered, "brace_add_app(demo)\n\nif(BUILD_TESTING)\n");
}

TEST(RenderTemplate, RemovesAnEmptyVariableOnTheLastLineWithoutNewline) {
    EXPECT_EQ(render_template("first\n@@EMPTY@@", vars), "first\n");
}

TEST(RenderTemplate, KeepsALineWhereAnEmptyVariableSitsBesideText) {
    EXPECT_EQ(render_template("a@@EMPTY@@b\n  @@EMPTY@@\n", vars), "ab\n  \n");
}

TEST(RenderTemplate, LeavesOtherAtSignsAndDollarBracesAlone) {
    const std::string text = "runs-on: ${{ matrix.os }}\n@PACKAGE_INIT@\nmaintainer@example.com\n";

    EXPECT_EQ(render_template(text, vars), text);
}

TEST(RenderTemplate, KeepsTextWithoutVariablesAsItIs) {
    EXPECT_EQ(render_template("", vars), "");
    EXPECT_EQ(render_template("no newline at the end", vars), "no newline at the end");
}

TEST(RenderTemplate, RejectsAnUnknownVariableWithItsLine) {
    EXPECT_EQ(error_message("ok\nproject(@@WS@@)\n"), "unknown template variable @@WS@@ on line 2");
}

TEST(RenderTemplate, RejectsAnUnknownVariableAloneOnALine) {
    EXPECT_EQ(error_message("@@MISSING@@\n"), "unknown template variable @@MISSING@@ on line 1");
}

TEST(RenderTemplate, RejectsAnUnterminatedVariable) {
    EXPECT_EQ(error_message("a\nb\n@@NAME\n"),
              "\"@@\" on line 3 does not start a template variable such as @@NAME@@");
}

TEST(RenderTemplate, RejectsAKeyThatIsNotUpperCase) {
    EXPECT_EQ(error_message("@@name@@"),
              "\"@@\" on line 1 does not start a template variable such as @@NAME@@");
}

TEST(RenderTemplate, DoesNotExpandMarkersInsideAValue) {
    const TemplateVars nested{{"NAME", "@@NAME_ID@@"}};

    EXPECT_EQ(render_template("x @@NAME@@ y\n", nested), "x @@NAME_ID@@ y\n");
}

TEST(RenderTemplate, KeepsALineHoldingOnlyANonEmptyVariable) {
    EXPECT_EQ(render_template("a\n@@NAME@@\nb\n", vars), "a\nmy-lib\nb\n");
}

TEST(RenderTemplate, RemovesConsecutiveEmptyVariableLines) {
    EXPECT_EQ(render_template("a\n@@EMPTY@@\n@@EMPTY@@\nb\n", vars), "a\nb\n");
}

TEST(RenderTemplate, RejectsALoneMarkerAtTheEnd) {
    EXPECT_EQ(error_message("x @@"),
              "\"@@\" on line 1 does not start a template variable such as @@NAME@@");
}

TEST(RenderTemplatePath, RejectsABareDotPrefixSegment) {
    EXPECT_THROW(static_cast<void>(render_template_path("dot-/x", vars)), Error);
}

TEST(RenderTemplatePath, RendersADotPrefixFollowedByAVariable) {
    EXPECT_EQ(render_template_path("dot-@@NAME@@", vars).generic_string(), ".my-lib");
}

TEST(RenderTemplatePath, RendersVariablesInEverySegment) {
    const std::filesystem::path rendered =
        render_template_path("include/@@NAME@@/@@NAME_ID@@_export.hpp", vars);

    EXPECT_EQ(rendered, std::filesystem::path("include") / "my-lib" / "my_lib_export.hpp");
}

TEST(RenderTemplatePath, TurnsALeadingDotPrefixIntoADot) {
    const std::filesystem::path rendered =
        render_template_path("dot-github/workflows/ci.yml", vars);

    EXPECT_EQ(rendered.generic_string(), ".github/workflows/ci.yml");
}

TEST(RenderTemplatePath, KeepsADotPrefixThatComesFromAValue) {
    const TemplateVars dotted{{"NAME", "dot-net"}};

    const std::filesystem::path rendered = render_template_path("src/@@NAME@@.cpp", dotted);

    EXPECT_EQ(rendered.generic_string(), "src/dot-net.cpp");
}

TEST(RenderTemplatePath, KeepsDotPrefixInsideASegment) {
    EXPECT_EQ(render_template_path("not-dot-file", vars).generic_string(), "not-dot-file");
}

TEST(RenderTemplatePath, RejectsASegmentThatRendersEmpty) {
    EXPECT_THROW(static_cast<void>(render_template_path("include/@@EMPTY@@/x.hpp", vars)), Error);
}

TEST(RenderTemplatePath, RejectsAValueThatAddsAFolder) {
    const TemplateVars escaping{{"NAME", "../outside"}};

    EXPECT_THROW(static_cast<void>(render_template_path("src/@@NAME@@.cpp", escaping)), Error);
}

TEST(RenderTemplatePath, RejectsADotDotSegment) {
    const TemplateVars parent{{"NAME", ".."}};

    EXPECT_THROW(static_cast<void>(render_template_path("@@NAME@@/x", parent)), Error);
}

} // namespace
} // namespace brace
