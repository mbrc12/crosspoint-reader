#include "BookDigest.h"

#include <Logging.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>

namespace bookdigest {
namespace {
// magic(4) + version(2) + chapterCount(2) + indexBytes(4) + textBytes(4).
constexpr size_t HEADER_BYTES = 16;
constexpr size_t RECORD_FIXED_BYTES = 20;  // spine, titleBytes, chars, textStart, textBytes, checkpoints
constexpr size_t READ_CHUNK = 256;

template <typename T>
bool writePod(HalFile& file, const T& value) {
  return file.write(reinterpret_cast<const uint8_t*>(&value), sizeof(T)) == sizeof(T);
}

template <typename T>
bool readPod(HalFile& file, T& value) {
  return file.read(reinterpret_cast<uint8_t*>(&value), sizeof(T)) == sizeof(T);
}

// Number of bytes in the codepoint at `position`, or 0 when the buffer ends
// inside it. utf8NextCodepoint() cannot see the end of a buffer, so a chunk split
// mid-character would otherwise read past it and count the pieces separately.
size_t codepointBytesIn(const unsigned char* position, const unsigned char* end) {
  const size_t available = static_cast<size_t>(end - position);
  if (available == 0) return 0;
  const unsigned char lead = *position;
  size_t length = 1;
  if (lead < 0x80) return 1;
  if ((lead & 0xE0) == 0xC0)
    length = 2;
  else if ((lead & 0xF0) == 0xE0)
    length = 3;
  else if ((lead & 0xF8) == 0xF0)
    length = 4;
  else
    return 1;  // stray continuation or invalid lead: count it as one byte
  return available < length ? 0 : length;
}
}  // namespace

DigestBuilder::DigestBuilder(HalFile& indexFile, HalFile& textFile) : indexFile(indexFile), textFile(textFile) {}

bool DigestBuilder::begin(const uint16_t count) {
  if (count > MAX_CHAPTERS) return false;
  chapterCount = count;
  written = 0;
  error = false;
  recordOffsets.clear();
  recordOffsets.reserve(count);
  // Header and record-offset table are rewritten by finish(), once the record
  // positions are known. They are written as zeros now rather than reserved by
  // seeking past the end: seeking beyond a freshly truncated file is not
  // portable across filesystems, and a failure there would abort the whole
  // build before the first chapter.
  static constexpr size_t ZERO_CHUNK = 32;
  const unsigned char zeros[ZERO_CHUNK] = {};
  size_t remaining = HEADER_BYTES + static_cast<size_t>(count) * sizeof(uint32_t);
  while (remaining > 0) {
    const size_t chunk = remaining < ZERO_CHUNK ? remaining : ZERO_CHUNK;
    if (indexFile.write(zeros, chunk) != chunk) {
      LOG_ERR("AIDG", "Cannot reserve the digest index");
      return false;
    }
    remaining -= chunk;
  }
  return true;
}

bool DigestBuilder::beginChapter(const uint16_t spine, const std::string& title) {
  if (error || written == chapterCount) return false;
  this->spine = spine;
  const size_t titleBytes = std::min(title.size(), MAX_TITLE_BYTES);
  const size_t safeBytes = static_cast<size_t>(utf8SafeTruncateBuffer(title.data(), static_cast<int>(titleBytes)));
  chapterTitle.assign(title.data(), safeBytes);
  chapterChars = 0;
  chapterBytes = 0;
  chapterTextStart = static_cast<uint32_t>(textFile.position());
  checkpoints.clear();
  checkpoints.push_back(0);
  return true;
}

bool DigestBuilder::append(const char* utf8, size_t length) {
  if (error) return true;
  const auto* data = reinterpret_cast<const unsigned char*>(utf8);
  if (data == nullptr || length == 0) return true;
  size_t index = 0;

  // A codepoint split by the previous call is completed before new data is
  // counted, so one character stays one offset.
  while (carryBytes > 0 && index < length) {
    carry[carryBytes++] = data[index++];
    if (codepointBytesIn(carry, carry + carryBytes) != 0) {
      if (!countCodepoint(carry, carryBytes)) return false;
      carryBytes = 0;
      break;
    }
  }

  while (index < length) {
    const size_t bytes = codepointBytesIn(data + index, data + length);
    if (bytes == 0) {
      // Incomplete tail: hold it until the next call.
      carryBytes = length - index;
      if (carryBytes > MAX_CARRY) {
        LOG_ERR("AIDG", "Overlong UTF-8 tail in chapter text");
        error = true;
        return false;
      }
      memcpy(carry, data + index, carryBytes);
      return true;
    }
    if (!countCodepoint(data + index, bytes)) return false;
    index += bytes;
  }
  return true;
}

bool DigestBuilder::countCodepoint(const unsigned char* bytes, const size_t length) {
  // Checkpoints record the byte offset of every CHECKPOINT_STRIDE-th visible
  // codepoint, so a later read walks at most that many steps.
  if (chapterChars % CHECKPOINT_STRIDE == 0 && chapterChars / CHECKPOINT_STRIDE == checkpoints.size()) {
    checkpoints.push_back(chapterBytes);
  }
  if (length > 0 && textFile.write(reinterpret_cast<const uint8_t*>(bytes), length) != static_cast<int>(length)) {
    LOG_ERR("AIDG", "Short write of chapter text");
    error = true;
    return false;
  }
  chapterBytes += static_cast<uint32_t>(length);
  ++chapterChars;
  return true;
}

bool DigestBuilder::endChapter() {
  // A chapter that ends inside a codepoint is truncated data; count those bytes
  // as one character rather than leaving them out of the text file.
  if (carryBytes > 0) {
    if (!countCodepoint(carry, carryBytes)) return false;
    carryBytes = 0;
  }
  if (error) return false;
  if (!writeRecord()) {
    error = true;
    return false;
  }
  ++written;
  return true;
}

bool DigestBuilder::writeRecord() {
  recordOffsets.push_back(static_cast<uint32_t>(indexFile.position()));
  const auto titleBytes = static_cast<uint16_t>(chapterTitle.size());
  const auto checkpointCount = static_cast<uint32_t>(checkpoints.size());
  const size_t checkpointBytes = checkpoints.size() * sizeof(uint32_t);
  return writePod(indexFile, spine) && writePod(indexFile, titleBytes) && writePod(indexFile, chapterChars) &&
         writePod(indexFile, chapterTextStart) && writePod(indexFile, chapterBytes) &&
         writePod(indexFile, checkpointCount) &&
         indexFile.write(reinterpret_cast<const uint8_t*>(chapterTitle.data()), titleBytes) == titleBytes &&
         indexFile.write(reinterpret_cast<const uint8_t*>(checkpoints.data()), checkpointBytes) == checkpointBytes;
}

bool DigestBuilder::finish() {
  if (error) return false;
  const auto indexBytes = static_cast<uint32_t>(indexFile.position());
  const auto textBytesTotal = static_cast<uint32_t>(textFile.position());
  if (!indexFile.seek(0) || !writePod(indexFile, MAGIC) || !writePod(indexFile, VERSION) ||
      !writePod(indexFile, written) || !writePod(indexFile, indexBytes) || !writePod(indexFile, textBytesTotal)) {
    return false;
  }
  const size_t tableBytes = recordOffsets.size() * sizeof(uint32_t);
  // The table sits right after the header; the cursor is at the end of the
  // records after writing them.
  if (tableBytes > 0 &&
      (!indexFile.seek(HEADER_BYTES) ||
       indexFile.write(reinterpret_cast<const uint8_t*>(recordOffsets.data()), tableBytes) != tableBytes)) {
    return false;
  }
  indexFile.flush();
  textFile.flush();
  return !error;
}

BookDigest::BookDigest(HalFile& indexFile, HalFile& textFile) : indexFile(indexFile), textFile(textFile) {}

bool BookDigest::open() {
  count = 0;
  recordOffsets.clear();
  if (!indexFile.seek(0)) return false;
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t chapters = 0;
  if (!readPod(indexFile, magic) || !readPod(indexFile, version) || !readPod(indexFile, chapters) ||
      !readPod(indexFile, indexBytes) || !readPod(indexFile, textBytes)) {
    return false;
  }
  if (magic != MAGIC || version != VERSION || chapters > MAX_CHAPTERS) {
    LOG_ERR("AIDG", "Unsupported digest (magic %u version %u chapters %u)", static_cast<unsigned>(magic),
            static_cast<unsigned>(version), static_cast<unsigned>(chapters));
    return false;
  }
  recordOffsets.resize(chapters);
  if (chapters > 0) {
    const size_t bytes = static_cast<size_t>(chapters) * sizeof(uint32_t);
    if (indexFile.read(reinterpret_cast<uint8_t*>(recordOffsets.data()), bytes) != static_cast<int>(bytes)) {
      return false;
    }
  }
  // A truncated or half-written cache must not be usable: every later read seeks
  // by these numbers.
  if (indexBytes < HEADER_BYTES + static_cast<uint32_t>(chapters) * sizeof(uint32_t)) return false;
  const auto indexSize = static_cast<uint32_t>(indexFile.fileSize());
  const auto textSize = static_cast<uint32_t>(textFile.fileSize());
  if (indexBytes > indexSize || textBytes > textSize) {
    LOG_ERR("AIDG", "Digest sizes exceed their files (%u/%u, %u/%u)", static_cast<unsigned>(indexBytes),
            static_cast<unsigned>(indexSize), static_cast<unsigned>(textBytes), static_cast<unsigned>(textSize));
    return false;
  }
  for (const uint32_t offset : recordOffsets) {
    if (offset < HEADER_BYTES + static_cast<uint32_t>(chapters) * sizeof(uint32_t) || offset >= indexBytes) {
      LOG_ERR("AIDG", "Digest record offset out of range: %u", static_cast<unsigned>(offset));
      recordOffsets.clear();
      return false;
    }
  }
  count = chapters;
  return true;
}

bool BookDigest::chapter(const uint16_t index, ChapterInfo& out) const {
  if (index >= count) return false;
  const uint32_t recordOffset = recordOffsets[index];
  if (!indexFile.seek(recordOffset)) return false;
  uint16_t titleBytes = 0;
  uint32_t checkpointCount = 0;
  if (!readPod(indexFile, out.spine) || !readPod(indexFile, titleBytes) || !readPod(indexFile, out.charCount) ||
      !readPod(indexFile, out.textStart) || !readPod(indexFile, out.textBytes) ||
      !readPod(indexFile, checkpointCount)) {
    return false;
  }
  if (titleBytes > MAX_TITLE_BYTES || checkpointCount > out.charCount / CHECKPOINT_STRIDE + 1) return false;
  const uint64_t recordEnd = static_cast<uint64_t>(recordOffset) + RECORD_FIXED_BYTES + titleBytes +
                             static_cast<uint64_t>(checkpointCount) * sizeof(uint32_t);
  if (recordEnd > indexBytes) {
    LOG_ERR("AIDG", "Chapter record %u runs past the index", static_cast<unsigned>(index));
    return false;
  }
  if (static_cast<uint64_t>(out.textStart) + out.textBytes > textBytes) {
    LOG_ERR("AIDG", "Chapter %u text range exceeds the digest", static_cast<unsigned>(index));
    return false;
  }
  out.title.resize(titleBytes);
  if (titleBytes > 0 && indexFile.read(reinterpret_cast<uint8_t*>(out.title.data()), titleBytes) != titleBytes) {
    return false;
  }
  out.recordOffset = recordOffset;
  return true;
}

bool BookDigest::byteOffsetFor(const ChapterInfo& info, const uint32_t charOffset, uint32_t& byteOffset) const {
  const uint32_t checkpointIndex = charOffset / CHECKPOINT_STRIDE;
  uint32_t relative = 0;
  if (checkpointIndex > 0) {
    const uint32_t checkpointOffset = info.recordOffset + RECORD_FIXED_BYTES +
                                      static_cast<uint32_t>(info.title.size()) +
                                      (checkpointIndex - 1) * static_cast<uint32_t>(sizeof(uint32_t));
    if (!indexFile.seek(checkpointOffset) || !readPod(indexFile, relative)) return false;
    if (relative > info.textBytes) return false;
  }
  if (!textFile.seek(info.textStart + relative)) return false;

  char buffer[READ_CHUNK];
  uint32_t chars = checkpointIndex * CHECKPOINT_STRIDE;
  while (chars < charOffset) {
    const uint32_t left = info.textBytes - relative;
    const size_t want = left < READ_CHUNK ? left : READ_CHUNK;
    if (want == 0) return false;
    const int got = textFile.read(buffer, want);
    if (got <= 0) return false;
    const auto* base = reinterpret_cast<const unsigned char*>(buffer);
    const auto* position = base;
    const auto* end = base + got;
    bool split = false;
    while (position < end && chars < charOffset) {
      const size_t bytes = codepointBytesIn(position, end);
      if (bytes == 0) {
        split = true;
        break;
      }
      position += bytes;
      ++chars;
    }
    relative += static_cast<uint32_t>(position - base);
    if (split && !textFile.seek(info.textStart + relative)) return false;
  }
  byteOffset = relative;
  return true;
}

bool BookDigest::readRange(const uint16_t index, const uint32_t startChar, const uint32_t endChar, std::string& out,
                           const size_t maxBytes) const {
  out.clear();
  ChapterInfo info;
  if (!chapter(index, info)) return false;
  if (startChar >= info.charCount || startChar >= endChar) return true;  // nothing to read
  const uint32_t lastChar = endChar < info.charCount ? endChar : info.charCount;
  uint32_t start = 0;
  if (!byteOffsetFor(info, startChar, start)) return false;
  if (!textFile.seek(info.textStart + start)) return false;

  char buffer[READ_CHUNK];
  uint32_t chars = startChar;
  uint32_t consumed = start;
  while (chars < lastChar && consumed < info.textBytes) {
    const size_t want = info.textBytes - consumed < READ_CHUNK ? info.textBytes - consumed : READ_CHUNK;
    const int got = textFile.read(buffer, want);
    if (got <= 0) return false;
    const auto* base = reinterpret_cast<const unsigned char*>(buffer);
    const auto* position = base;
    const auto* end = base + got;
    bool split = false;
    while (position < end && chars < lastChar) {
      const size_t length = codepointBytesIn(position, end);
      if (length == 0) {
        split = true;
        break;
      }
      // Stop cleanly at the byte cap; the caller decides whether that matters.
      if (out.size() + length > maxBytes) return true;
      out.append(reinterpret_cast<const char*>(position), length);
      position += length;
      ++chars;
    }
    consumed += static_cast<uint32_t>(position - base);
    // The chunk ended inside a codepoint, so the next read must start at its
    // first byte rather than after the whole chunk.
    if (split && !textFile.seek(info.textStart + consumed)) return false;
  }
  return true;
}

}  // namespace bookdigest
