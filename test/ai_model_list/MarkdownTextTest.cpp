#include <MarkdownText.h>
#include <gtest/gtest.h>

#include <string>

namespace {
std::string convert(const std::string& markdown, const size_t maxBytes = 4096) {
  return markdownToPlainText(markdown.data(), markdown.size(), maxBytes);
}
}  // namespace

TEST(MarkdownText, RemovesInlineEmphasisAndLinks) {
  EXPECT_EQ(convert("This is **bold**, *italic* and `code`."), "This is bold, italic and code.");
  EXPECT_EQ(convert("See [the docs](https://example.com/x) for more."), "See the docs for more.");
  EXPECT_EQ(convert("A lone 2 * 3 asterisk stays."), "A lone 2  3 asterisk stays.");
}

TEST(MarkdownText, HeadingsBecomeSeparateParagraphs) {
  EXPECT_EQ(convert("## Plot\nAlice follows a rabbit."), "Plot\n\nAlice follows a rabbit.");
  EXPECT_EQ(convert("###Deep hashes are prose"), "###Deep hashes are prose");
}

TEST(MarkdownText, ListsUseBulletsAndKeepNumbering) {
  EXPECT_EQ(convert("- first\n- second"), "\xe2\x80\xa2 first\n\xe2\x80\xa2 second");
  EXPECT_EQ(convert("1. first\n2. second"), "1. first\n2. second");
}

TEST(MarkdownText, CodeFencesKeepTheirLines) {
  EXPECT_EQ(convert("```\nint main() {\n  return 0;\n}\n```"), "int main() {\n  return 0;\n}");
}

TEST(MarkdownText, CollapsesBlankLinesAndTrimsEnds) {
  EXPECT_EQ(convert("one\n\n\n\n two \n\n"), "one\n\ntwo");
}

TEST(MarkdownText, StopsAtTheByteBudget) {
  const std::string text = convert("alpha\nbeta\ngamma", 7);
  EXPECT_LE(text.size(), 7u);
  EXPECT_EQ(text, "alpha");
}
