#include "AiBookDigest.h"

#include <BookDigest.h>
#include <ChapterTextExtractor.h>
#include <Epub.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <Print.h>

namespace ai {
namespace {
constexpr size_t SPINE_BUFFER_BYTES = 2048;

struct AppendContext {
  bookdigest::DigestBuilder* builder = nullptr;
  bool failed = false;
};

bool appendText(void* context, const char* text, const size_t length) {
  auto& append = *static_cast<AppendContext*>(context);
  if (append.failed) return false;
  if (!append.builder->append(text, length)) {
    append.failed = true;
    return false;
  }
  return true;
}

// Feeds the chapter into the extractor as it arrives, so a large chapter never
// has to be held whole in RAM.
class ExtractPrint final : public Print {
 public:
  explicit ExtractPrint(bookdigest::ChapterTextExtractor::Stream* stream) : stream(stream) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (failed || stream == nullptr) return 0;
    if (!stream->feed(reinterpret_cast<const char*>(data), size, false)) {
      failed = true;
      return 0;
    }
    return size;
  }
  size_t write(const uint8_t value) override { return write(&value, 1); }

  void finish() {
    if (stream != nullptr && !failed && !stream->feed(nullptr, 0, true)) failed = true;
  }
  bool failed = false;

 private:
  bookdigest::ChapterTextExtractor::Stream* stream = nullptr;
};

std::string chapterTitle(const Epub& epub, const uint16_t spine) {
  // A spine item can own several TOC entries (anchors); the first one names it.
  const int tocCount = epub.getTocItemsCount();
  for (int i = 0; i < tocCount; ++i) {
    const auto toc = epub.getTocItem(i);
    if (toc.spineIndex == static_cast<int16_t>(spine) && !toc.title.empty()) return toc.title;
  }
  return {};
}
}  // namespace

std::string digestPath(const Epub& epub) { return epub.getCachePath() + "/ai_index.bin"; }

bool hasBookDigest(const Epub& epub) {
  return Storage.exists(digestPath(epub).c_str()) && Storage.exists((epub.getCachePath() + "/ai_text.bin").c_str());
}

bool buildBookDigest(Epub& epub) {
  const int spineCount = epub.getSpineItemsCount();
  if (spineCount <= 0 || spineCount > static_cast<int>(bookdigest::MAX_CHAPTERS)) {
    LOG_ERR("AIDG", "Unusable spine count for the digest: %d", spineCount);
    return false;
  }
  const std::string indexPath = digestPath(epub);
  const std::string textPath = epub.getCachePath() + "/ai_text.bin";
  const std::string tmpIndex = indexPath + ".tmp";
  const std::string tmpText = textPath + ".tmp";

  HalFile indexFile;
  HalFile textFile;
  if (!Storage.openFileForWrite("AIDG", tmpIndex, indexFile) || !Storage.openFileForWrite("AIDG", tmpText, textFile)) {
    LOG_ERR("AIDG", "Cannot create digest files");
    Storage.remove(tmpIndex.c_str());
    Storage.remove(tmpText.c_str());
    return false;
  }

  bookdigest::DigestBuilder builder(indexFile, textFile);
  bool ok = builder.begin(static_cast<uint16_t>(spineCount));
  if (!ok) LOG_ERR("AIDG", "Cannot start a digest for %d chapters", spineCount);
  for (int spine = 0; ok && spine < spineCount; ++spine) {
    const auto entry = epub.getSpineItem(spine);
    if (!builder.beginChapter(static_cast<uint16_t>(spine), chapterTitle(epub, static_cast<uint16_t>(spine)))) {
      LOG_ERR("AIDG", "Cannot start chapter %d", spine);
      ok = false;
      break;
    }
    AppendContext append{&builder, false};
    bookdigest::ChapterTextExtractor::Stream* extractor = bookdigest::ChapterTextExtractor::create(appendText, &append);
    if (extractor == nullptr) {
      LOG_ERR("AIDG", "Out of memory for the chapter parser");
      ok = false;
      break;
    }
    ExtractPrint print(extractor);
    // A read that fails half-way would leave a chapter short without saying so,
    // and every later tool answer would be quietly incomplete.
    const bool read = epub.readItemContentsToStream(entry.href, print, SPINE_BUFFER_BYTES);
    print.finish();
    bookdigest::ChapterTextExtractor::destroy(extractor);
    if (!read || print.failed || append.failed) {
      LOG_ERR("AIDG", "Chapter %d could not be indexed", spine);
      ok = false;
    }
    if (!builder.endChapter()) {
      LOG_ERR("AIDG", "Cannot write the record for chapter %d", spine);
      ok = false;
    }
  }
  if (ok) ok = builder.finish();
  // Either open may have failed, which leaves that handle unopened; close()
  // asserts on such a handle.
  if (indexFile.isOpen()) indexFile.close();
  if (textFile.isOpen()) textFile.close();

  if (!ok) {
    LOG_ERR("AIDG", "Digest build failed after %u chapter(s)", static_cast<unsigned>(builder.chaptersWritten()));
    Storage.remove(tmpIndex.c_str());
    Storage.remove(tmpText.c_str());
    return false;
  }
  // replaceFile, not rename: rename refuses to overwrite an existing digest,
  // which is exactly the case when a previous build left one behind.
  if (!Storage.replaceFile(tmpIndex.c_str(), indexPath.c_str()) ||
      !Storage.replaceFile(tmpText.c_str(), textPath.c_str())) {
    LOG_ERR("AIDG", "Cannot move the digest into the cache");
    Storage.remove(tmpIndex.c_str());
    Storage.remove(tmpText.c_str());
    return false;
  }
  LOG_INF("AIDG", "Built AI digest for %d chapter(s)", spineCount);
  return true;
}

}  // namespace ai
