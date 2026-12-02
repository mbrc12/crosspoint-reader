#include <BookDigest.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>

namespace {
// A chapter whose offsets cross a CHECKPOINT_STRIDE boundary, plus multibyte
// text so codepoint counting and byte offsets differ.
const char kAscii[] =
    "Alice was beginning to get very tired of sitting by her sister on the bank, and of having nothing to do. ";
const char kHindi[] =
    "\xe0\xa4\x85\xe0\xa4\xb2\xe0\xa4\xbf\xe0\xa4\xb8 "               // "अलिस "
    "\xe0\xa4\x95\xe0\xa5\x87 \xe0\xa4\xb8\xe0\xa4\xbe\xe0\xa4\xa5";  // "के साथ"

struct Fixture {
  HalFile indexFile;
  HalFile textFile;

  bool build() {
    bookdigest::DigestBuilder builder(indexFile, textFile);
    if (!builder.begin(2)) return false;
    if (!builder.beginChapter(0, "Down the Rabbit-Hole")) return false;
    for (int i = 0; i < 6; ++i) {
      if (!builder.append(kAscii, sizeof(kAscii) - 1)) return false;
    }
    if (!builder.endChapter()) return false;
    if (!builder.beginChapter(1, "The Pool of Tears")) return false;
    if (!builder.append(kHindi, sizeof(kHindi) - 1)) return false;
    if (!builder.endChapter()) return false;
    return builder.finish();
  }
};
}  // namespace

TEST(BookDigest, RoundTripsChapterMetadata) {
  Fixture fixture;
  ASSERT_TRUE(fixture.build());
  bookdigest::BookDigest digest(fixture.indexFile, fixture.textFile);
  ASSERT_TRUE(digest.open());
  ASSERT_EQ(digest.chapterCount(), 2);

  bookdigest::ChapterInfo first;
  ASSERT_TRUE(digest.chapter(0, first));
  EXPECT_EQ(first.spine, 0);
  EXPECT_EQ(first.title, "Down the Rabbit-Hole");
  EXPECT_EQ(first.textBytes, 6u * (sizeof(kAscii) - 1));
  // ASCII: one byte per codepoint.
  EXPECT_EQ(first.charCount, 6u * (sizeof(kAscii) - 1));

  bookdigest::ChapterInfo second;
  ASSERT_TRUE(digest.chapter(1, second));
  EXPECT_EQ(second.spine, 1);
  EXPECT_EQ(second.charCount, 11u);  // 5 + 6 codepoints, 3 bytes each plus a space
  EXPECT_EQ(second.textBytes, sizeof(kHindi) - 1);
}

TEST(BookDigest, ReadsRangesAcrossCheckpointsAndMultibyteText) {
  Fixture fixture;
  ASSERT_TRUE(fixture.build());
  bookdigest::BookDigest digest(fixture.indexFile, fixture.textFile);
  ASSERT_TRUE(digest.open());

  std::string out;
  ASSERT_TRUE(digest.readRange(0, 0, 5, out, 256));
  EXPECT_EQ(out, "Alice");

  // Straddles the first checkpoint (128 codepoints) and must still be exact.
  ASSERT_TRUE(digest.readRange(0, 126, 132, out, 256));
  std::string expected;
  for (uint32_t i = 126; i < 132; ++i) expected.push_back(kAscii[i % (sizeof(kAscii) - 1)]);
  EXPECT_EQ(out, expected);

  // Multibyte: 4 bytes per devanagari codepoint, so char and byte offsets differ.
  ASSERT_TRUE(digest.readRange(1, 0, 4, out, 256));
  EXPECT_EQ(out, "\xe0\xa4\x85\xe0\xa4\xb2\xe0\xa4\xbf\xe0\xa4\xb8");
  ASSERT_TRUE(digest.readRange(1, 6, 10, out, 256));
  EXPECT_EQ(out, "\xe0\xa5\x87 \xe0\xa4\xb8\xe0\xa4\xbe");
}

TEST(BookDigest, ClampsAndCaps) {
  Fixture fixture;
  ASSERT_TRUE(fixture.build());
  bookdigest::BookDigest digest(fixture.indexFile, fixture.textFile);
  ASSERT_TRUE(digest.open());

  std::string out;
  // Past the end of the chapter: clamped, not an error.
  ASSERT_TRUE(digest.readRange(0, 5, 1000000, out, 8));
  EXPECT_EQ(out.size(), 8u);
  EXPECT_EQ(out, " was beg");
  // Empty range reads nothing.
  ASSERT_TRUE(digest.readRange(1, 9, 9, out, 256));
  EXPECT_TRUE(out.empty());
  // Unknown chapter fails.
  EXPECT_FALSE(digest.readRange(2, 0, 1, out, 256));
}

TEST(BookDigest, RejectsForeignIndex) {
  Fixture fixture;
  ASSERT_TRUE(fixture.build());
  fixture.indexFile.data[0] ^= 0xFF;
  bookdigest::BookDigest digest(fixture.indexFile, fixture.textFile);
  EXPECT_FALSE(digest.open());
}

TEST(BookDigest, CountsACodepointSplitAcrossAppendsAsOne) {
  HalFile index;
  HalFile text;
  bookdigest::DigestBuilder builder(index, text);
  ASSERT_TRUE(builder.begin(1));
  ASSERT_TRUE(builder.beginChapter(0, "Split"));
  // "a" + the three bytes of a Euro sign, split so the sign arrives in pieces.
  // Concatenated after the literal on purpose: a hex escape would swallow the
  // following characters.
  const char euro[] = "\xE2\x82\xAC";
  ASSERT_TRUE(builder.append("a", 1));
  ASSERT_TRUE(builder.append(euro, 1));
  ASSERT_TRUE(builder.append(euro + 1, 2));
  ASSERT_TRUE(builder.append("b", 1));
  ASSERT_TRUE(builder.endChapter());
  ASSERT_TRUE(builder.finish());

  bookdigest::BookDigest reader(index, text);
  ASSERT_TRUE(reader.open());
  bookdigest::ChapterInfo info;
  ASSERT_TRUE(reader.chapter(0, info));
  // Three characters: "a", the Euro sign, "b". A per-chunk count would see four.
  EXPECT_EQ(info.charCount, 3u);
  std::string out;
  ASSERT_TRUE(reader.readRange(0, 0, info.charCount, out, 64));
  EXPECT_EQ(out, std::string("a") + euro + "b");
}

TEST(BookDigest, RejectsAnIndexWhoseSizesExceedItsFile) {
  HalFile index;
  HalFile text;
  bookdigest::DigestBuilder builder(index, text);
  ASSERT_TRUE(builder.begin(1));
  ASSERT_TRUE(builder.beginChapter(0, "T"));
  ASSERT_TRUE(builder.append("hello", 5));
  ASSERT_TRUE(builder.endChapter());
  ASSERT_TRUE(builder.finish());

  // Truncate the text file: the header still claims five text bytes.
  text.data.resize(2);
  bookdigest::BookDigest reader(index, text);
  EXPECT_FALSE(reader.open());
}

TEST(BookDigest, ReadsAcrossManyChunkBoundariesWithMultibyteText) {
  HalFile index;
  HalFile text;
  bookdigest::DigestBuilder builder(index, text);
  ASSERT_TRUE(builder.begin(1));
  ASSERT_TRUE(builder.beginChapter(0, "Boundaries"));
  // Three-byte codepoints packed so that 256-byte read chunks land mid-character
  // at several different phases.
  std::string source;
  for (int i = 0; i < 400; ++i) source += "\xE2\x82\xAC";
  ASSERT_TRUE(builder.append(source.data(), source.size()));
  ASSERT_TRUE(builder.endChapter());
  ASSERT_TRUE(builder.finish());

  bookdigest::BookDigest reader(index, text);
  ASSERT_TRUE(reader.open());
  bookdigest::ChapterInfo info;
  ASSERT_TRUE(reader.chapter(0, info));
  EXPECT_EQ(info.charCount, 400u);

  std::string all;
  ASSERT_TRUE(reader.readRange(0, 0, info.charCount, all, 8192));
  EXPECT_EQ(all, source);

  // Read everything past a checkpoint whose char offset lands mid-character.
  std::string tail;
  ASSERT_TRUE(reader.readRange(0, 399, 400, tail, 64));
  EXPECT_EQ(tail, std::string("\xE2\x82\xAC"));
}

TEST(BookDigest, ReservesTheHeaderAndTableWithoutSeekingPastEnd) {
  HalFile index;
  HalFile text;
  bookdigest::DigestBuilder builder(index, text);
  // A freshly truncated file is empty; the builder must not rely on seeking
  // beyond its end, which some filesystems refuse.
  ASSERT_TRUE(builder.begin(1));
  EXPECT_EQ(index.data.size(), 16u + 1u * sizeof(uint32_t));
  ASSERT_TRUE(builder.beginChapter(0, "One"));
  ASSERT_TRUE(builder.append("text", 4));
  ASSERT_TRUE(builder.endChapter());
  ASSERT_TRUE(builder.finish());

  bookdigest::BookDigest reader(index, text);
  ASSERT_TRUE(reader.open());
  EXPECT_EQ(reader.chapterCount(), 1u);
  bookdigest::ChapterInfo info;
  ASSERT_TRUE(reader.chapter(0, info));
  EXPECT_EQ(info.charCount, 4u);
}
