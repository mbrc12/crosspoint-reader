#include <MarkdownDocument.h>
#include <MarkdownLayout.h>
#include <gtest/gtest.h>

#include <string>
namespace {
uint16_t measure(void*, const char* text, const size_t length, const markdown::RunStyle) {
  return static_cast<uint16_t>(length * 6);
}
std::string dump(const std::string& source) {
  markdown::Document doc;
  markdown::parse(source.data(), source.size(), doc);
  markdown::LayoutOptions options;
  options.maxWidth = 400;
  markdown::Layout lines;
  markdown::layout(doc, options, measure, nullptr, lines);
  std::string out;
  for (const auto& line : lines.lines) {
    out += "[";
    for (const auto& word : line.words) out += word.text + "|";
    out += "]\n";
  }
  return out;
}
}  // namespace
// Lists reach the screen through this layout, so the marker and the first words
// must share a line for both tight and loose lists.

TEST(MarkdownListLayout, KeepsTightItemTextAfterTheBullet) {
  const std::string out = dump("- one\n- two\n");
  EXPECT_NE(out.find("[-| one|]"), std::string::npos) << out;
  EXPECT_NE(out.find("[-| two|]"), std::string::npos) << out;
}

TEST(MarkdownListLayout, KeepsLooseItemTextAfterTheBullet) {
  // A blank line between items makes them loose: md4c then reports the item's
  // text as a paragraph inside the item.
  const std::string out = dump("- one\n\n- two\n\n");
  EXPECT_NE(out.find("[-| one|]"), std::string::npos) << out;
  EXPECT_NE(out.find("[-| two|]"), std::string::npos) << out;
}

TEST(MarkdownListLayout, NumbersLooseOrderedItemsOnTheirLine) {
  const std::string out = dump("1. one\n\n2. two\n");
  EXPECT_NE(out.find("[1.| one|]"), std::string::npos) << out;
  EXPECT_NE(out.find("[2.| two|]"), std::string::npos) << out;
}
