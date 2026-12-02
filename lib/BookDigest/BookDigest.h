#pragma once

#include <HalStorage.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Plain-text index of a book, addressed in the same coordinates the reader
// already uses: chapter-relative UTF-8 codepoint offsets (Page::visibleTextOffset).
// A model tool can then ask for an exact character range without re-parsing
// XHTML, and without loading a chapter into RAM.
//
// Two files per book, next to the other caches:
//   ai_index.bin  header, chapter-record offset table, chapter records
//   ai_text.bin   the chapters' visible text concatenated, UTF-8
// Byte offsets inside a chapter are recovered from sparse checkpoints, so a
// range read seeks straight to the neighbourhood and walks at most
// CHECKPOINT_STRIDE codepoints.
namespace bookdigest {

constexpr uint32_t MAGIC = 0x47444941;  // "AIDG" little-endian
constexpr uint16_t VERSION = 1;
// Codepoints between byte-offset checkpoints. Larger trades a longer walk per
// read for a smaller index; 128 keeps the walk negligible and the index small.
constexpr uint32_t CHECKPOINT_STRIDE = 128;
constexpr size_t MAX_TITLE_BYTES = 192;
constexpr size_t MAX_CHAPTERS = 4096;

struct ChapterInfo {
  uint16_t spine = 0;
  uint32_t charCount = 0;     // visible codepoints in this chapter
  uint32_t textStart = 0;     // byte offset within ai_text.bin
  uint32_t textBytes = 0;     // bytes occupied by the chapter's text
  uint32_t recordOffset = 0;  // byte offset of this record within ai_index.bin
  std::string title;
};

// Streams chapter text into the two files. append() takes the same visible text
// ChapterHtmlSlimParser counts, so the resulting offsets match page offsets.
class DigestBuilder {
 public:
  DigestBuilder(HalFile& indexFile, HalFile& textFile);

  // chapterCount reserves the record-offset table; call once before chapters.
  bool begin(uint16_t count);
  bool beginChapter(uint16_t spine, const std::string& title);
  bool append(const char* utf8, size_t length);
  bool endChapter();
  // Writes the header and the record-offset table, then flushes.
  bool finish();

  bool failed() const { return error; }
  uint16_t chaptersWritten() const { return written; }

 private:
  bool writeRecord();
  // Counts one codepoint: a checkpoint when the stride lands on it, then the
  // bytes themselves.
  bool countCodepoint(const unsigned char* bytes, size_t length);

  static constexpr size_t MAX_CARRY = 4;

  HalFile& indexFile;
  HalFile& textFile;
  // Bytes of a codepoint split across two append() calls.
  unsigned char carry[MAX_CARRY] = {};
  size_t carryBytes = 0;
  uint16_t chapterCount = 0;
  uint16_t written = 0;
  bool error = false;

  uint16_t spine = 0;
  std::string chapterTitle;
  uint32_t chapterChars = 0;
  uint32_t chapterBytes = 0;
  uint32_t chapterTextStart = 0;
  std::vector<uint32_t> checkpoints;
  std::vector<uint32_t> recordOffsets;
};

// Read side. open() loads the header and the record-offset table only.
class BookDigest {
 public:
  // Both files must outlive the digest.
  BookDigest(HalFile& indexFile, HalFile& textFile);

  bool open();
  uint16_t chapterCount() const { return count; }
  // Reads one chapter record; title is capped at MAX_TITLE_BYTES.
  bool chapter(uint16_t index, ChapterInfo& out) const;
  // Reads the codepoint range [startChar, endChar) of a chapter as UTF-8.
  // Clamped to the chapter, and to maxBytes of output.
  bool readRange(uint16_t index, uint32_t startChar, uint32_t endChar, std::string& out, size_t maxBytes) const;

 private:
  bool byteOffsetFor(const ChapterInfo& info, uint32_t charOffset, uint32_t& byteOffset) const;

  HalFile& indexFile;
  HalFile& textFile;
  uint16_t count = 0;
  uint32_t indexBytes = 0;
  uint32_t textBytes = 0;
  std::vector<uint32_t> recordOffsets;
};

}  // namespace bookdigest
