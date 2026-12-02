#include <MarkdownDocument.h>
#include <MarkdownLayout.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

namespace {
markdown::Document parse(const std::string& text) {
  markdown::Document document;
  EXPECT_TRUE(markdown::parse(text.data(), text.size(), document));
  return document;
}

std::string plain(const markdown::Document& document) { return markdown::toPlainText(document); }

uint16_t measureFixed(void*, const char* text, const size_t length, const markdown::RunStyle) {
  // Six pixels per character keeps the wrap arithmetic easy to follow.
  return static_cast<uint16_t>(length * 6);
}
}  // namespace

TEST(MarkdownDocument, ParsesHeadingsAndParagraphs) {
  const auto document = parse("# Title\n\nBody text.");
  ASSERT_GE(document.blocks.size(), 2u);
  EXPECT_EQ(document.blocks[0].kind, markdown::BlockKind::Heading1);
  EXPECT_EQ(document.blocks[0].runs[0].text, "Title");
  EXPECT_EQ(document.blocks[1].kind, markdown::BlockKind::Paragraph);
  EXPECT_EQ(document.blocks[1].runs[0].text, "Body text.");
}

TEST(MarkdownDocument, MarksBoldItalicAndCode) {
  const auto document = parse("plain **bold** *italic* `code`");
  ASSERT_EQ(document.blocks.size(), 1u);
  bool bold = false;
  bool italic = false;
  bool code = false;
  for (const auto& run : document.blocks[0].runs) {
    if (run.style == markdown::RunStyle::Bold && run.text == "bold") bold = true;
    if (run.style == markdown::RunStyle::Italic && run.text == "italic") italic = true;
    if (run.style == markdown::RunStyle::Code && run.text == "code") code = true;
  }
  EXPECT_TRUE(bold);
  EXPECT_TRUE(italic);
  EXPECT_TRUE(code);
}

TEST(MarkdownDocument, NumbersOrderedListItems) {
  const auto document = parse("1. one\n2. two\n");
  ASSERT_GE(document.blocks.size(), 2u);
  EXPECT_EQ(document.blocks[0].kind, markdown::BlockKind::Numbered);
  EXPECT_EQ(document.blocks[0].marker, "1.");
  EXPECT_EQ(document.blocks[1].marker, "2.");
}

TEST(MarkdownDocument, KeepsBulletsAndDropsEmptyBlocks) {
  const auto document = parse("- first\n- second\n");
  ASSERT_EQ(document.blocks.size(), 2u);
  EXPECT_EQ(document.blocks[0].kind, markdown::BlockKind::Bullet);
  EXPECT_EQ(document.blocks[0].depth, 1);
}

TEST(MarkdownDocument, StopsAtTheByteBudget) {
  std::string huge(64 * 1024, 'a');
  const auto document = parse(huge);
  EXPECT_TRUE(document.truncated);
  EXPECT_LT(plain(document).size(), 64 * 1024);
}

TEST(MarkdownLayout, WrapsWordsToTheAvailableWidth) {
  markdown::Document document;
  markdown::parse("aaaa bbbb cccc", 14, document);
  markdown::LayoutOptions options;
  options.maxWidth = 40;  // one four-letter word (24 px) fits, two do not
  markdown::Layout lines;
  ASSERT_TRUE(markdown::layout(document, options, measureFixed, nullptr, lines));
  ASSERT_EQ(lines.lines.size(), 3u);
  for (const auto& line : lines.lines) EXPECT_EQ(line.words.size(), 1u);
}

TEST(MarkdownLayout, MarksTheFirstLineOfEachBlock) {
  markdown::Document document;
  markdown::parse("# Head\n\nBody", 12, document);
  markdown::LayoutOptions options;
  options.maxWidth = 400;
  markdown::Layout lines;
  ASSERT_TRUE(markdown::layout(document, options, measureFixed, nullptr, lines));
  ASSERT_GE(lines.lines.size(), 2u);
  EXPECT_TRUE(lines.lines[0].startsBlock);
  EXPECT_TRUE(lines.lines[1].startsBlock);
  EXPECT_EQ(lines.lines[0].blockHeight, 1);
}

TEST(MarkdownLayout, KeepsTheSpacesBetweenWords) {
  markdown::Document document;
  markdown::parse("one two three", 13, document);
  markdown::LayoutOptions options;
  options.maxWidth = 400;
  markdown::Layout lines;
  ASSERT_TRUE(markdown::layout(document, options, measureFixed, nullptr, lines));
  ASSERT_EQ(lines.lines.size(), 1u);
  std::string joined;
  for (const auto& word : lines.lines[0].words) joined += word.text;
  EXPECT_EQ(joined, "one two three");
}

TEST(MarkdownLayout, DropsTheSpaceAtTheStartOfAWrappedLine) {
  markdown::Document document;
  markdown::parse("aaaa bbbb", 9, document);
  markdown::LayoutOptions options;
  options.maxWidth = 30;  // one four-letter word per line
  markdown::Layout lines;
  ASSERT_TRUE(markdown::layout(document, options, measureFixed, nullptr, lines));
  ASSERT_EQ(lines.lines.size(), 2u);
  EXPECT_EQ(lines.lines[0].words[0].text, "aaaa");
  // The wrap drops the separator, so the line starts flush left.
  EXPECT_EQ(lines.lines[1].words[0].text, "bbbb");
}

TEST(MarkdownLayout, DisplaysHeadingAndBulletWithStyles) {
  markdown::Document document;
  const std::string input = "## Heading\n\n- First item\n";
  ASSERT_TRUE(markdown::parse(input.data(), input.size(), document));
  markdown::LayoutOptions options;
  options.maxWidth = 400;
  markdown::Layout lines;
  ASSERT_TRUE(markdown::layout(document, options, measureFixed, nullptr, lines));
  ASSERT_GE(lines.lines.size(), 2u);
  ASSERT_FALSE(lines.lines[0].words.empty());
  EXPECT_EQ(lines.lines[0].words[0].style, markdown::RunStyle::Bold);
  ASSERT_FALSE(lines.lines[1].words.empty());
  EXPECT_EQ(lines.lines[1].words[0].text, "-");
}
