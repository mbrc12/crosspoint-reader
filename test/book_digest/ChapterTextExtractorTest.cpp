#include <ChapterTextExtractor.h>
#include <gtest/gtest.h>

#include <string>

namespace {
struct Collector {
  std::string text;
};

bool collect(void* context, const char* text, const size_t length) {
  static_cast<Collector*>(context)->text.append(text, length);
  return true;
}

std::string extract(const std::string& html) {
  Collector collector;
  EXPECT_TRUE(bookdigest::ChapterTextExtractor::extract(html.data(), html.size(), collect, &collector));
  return collector.text;
}
}  // namespace

TEST(ChapterTextExtractor, SkipsHeadStyleAndTitle) {
  const auto text = extract(
      "<html><head><title>Hidden</title><style>p{color:red}</style></head>"
      "<body><p>Visible text</p></body></html>");
  EXPECT_EQ(text.find("Hidden"), std::string::npos);
  EXPECT_EQ(text.find("color"), std::string::npos);
  EXPECT_NE(text.find("Visible text"), std::string::npos);
}

TEST(ChapterTextExtractor, KeepsRubyReadingsAndDropsParentheses) {
  // The page parser counts ruby readings as visible codepoints (only <rp> is
  // hidden), so the digest must keep them or every later offset drifts.
  const auto text = extract("<html><body><p><ruby>Kanji<rp>(</rp><rt>reading</rt><rp>)</rp></ruby></p></body></html>");
  EXPECT_NE(text.find("Kanji"), std::string::npos);
  EXPECT_NE(text.find("reading"), std::string::npos);
  EXPECT_EQ(text.find("("), std::string::npos);
}

TEST(ChapterTextExtractor, ExpandsNumericReferencesLikeThePageParser) {
  // A numeric reference becomes one codepoint, so it must count as one offset.
  const auto text = extract("<html><body><p>a&#8212;b</p></body></html>");
  EXPECT_NE(text.find("a"), std::string::npos);
  EXPECT_EQ(text.find("8212"), std::string::npos);
  EXPECT_NE(text.find("b"), std::string::npos);
}

TEST(ChapterTextExtractor, NamedEntitiesBehaveLikeThePageParser) {
  // Both parsers build the vendored expat with XML_GE=0, so a named entity that
  // the document does not declare stops the parse in the page parser as well.
  // Matching that is deliberate: a digest that read further than the page
  // parser would report offsets the reader cannot map back to a page.
  Collector collector;
  const std::string html = "<!DOCTYPE html><html><body><p>a&mdash;b</p></body></html>";
  bookdigest::ChapterTextExtractor::extract(html.data(), html.size(), collect, &collector);
  EXPECT_EQ(collector.text.find("&mdash;"), std::string::npos);
}

TEST(ChapterTextExtractor, IgnoresTextOutsideBody) {
  EXPECT_EQ(extract("<html><head><title>t</title></head><body></body></html>").find("t"), std::string::npos);
}

TEST(ChapterTextExtractor, RejectsAnUnterminatedDocumentWithoutCrashing) {
  // Expat holds character data until it must flush, so an unclosed document
  // yields nothing; the page parser loses the same text. The digest must only
  // agree with it, and must not crash or leak the parser.
  Collector collector;
  const std::string html = "<html><body><p>Some text";
  EXPECT_FALSE(bookdigest::ChapterTextExtractor::extract(html.data(), html.size(), collect, &collector));
}
