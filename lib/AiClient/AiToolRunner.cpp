#include "AiToolRunner.h"

#include <ArduinoJson.h>
#include <BookDigest.h>
#include <Logging.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>

#ifdef ARDUINO
#include <HalMemory.h>
#include <esp_heap_caps.h>
#endif

namespace ai {
namespace {
bool isBeyond(const ai::Boundary& boundary, const uint16_t chapter, const uint32_t offset) {
  if (chapter > boundary.chapterLimit) return true;
  return chapter == boundary.chapterLimit && offset > boundary.charOffset;
}

// The reader's own coordinate is a codepoint count; the digest reports the same
// unit, so no conversion is needed here.
uint32_t clampToBoundary(const ai::Boundary& boundary, const uint16_t chapter, const uint32_t end) {
  if (chapter < boundary.chapterLimit) return end;
  return end < boundary.charOffset ? end : boundary.charOffset;
}
}  // namespace

ToolRunner::ToolRunner(bookdigest::BookDigest& digest, const Boundary boundary, const ToolLimits limits)
    : digest(digest), boundary(boundary), limits(limits) {}

namespace {
#ifdef ARDUINO
class PsramAllocator final : public ArduinoJson::Allocator {
 public:
  void* allocate(size_t size) override { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  void deallocate(void* ptr) override { heap_caps_free(ptr); }
  void* reallocate(void* ptr, size_t size) override {
    return heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
};
#endif

#ifdef ARDUINO
// Copies a Print sink's bytes into a caller-owned buffer, refusing to overrun it.
class BufferSink final : public Print {
 public:
  BufferSink(uint8_t* buffer, size_t capacity) : buffer(buffer), capacity(capacity) {}
  size_t write(const uint8_t value) override { return write(&value, 1); }
  size_t write(const uint8_t* data, size_t size) override {
    if (overflowed || size > capacity - used) {
      overflowed = true;
      return 0;
    }
    memcpy(buffer + used, data, size);
    used += size;
    return size;
  }

  size_t used = 0;
  bool overflowed = false;

 private:
  uint8_t* buffer;
  size_t capacity;
};
#endif
}  // namespace

bool ToolRunner::run(const AiToolCalls& calls, std::vector<ToolOutput>& results) {
  results.clear();
  results.reserve(calls.count());
  for (size_t i = 0; i < calls.count(); ++i) {
    const auto& call = calls.call(i);
    if (call.truncated) {
      ToolOutput tooLarge;
      tooLarge.text = R"({"error":"arguments_too_large"})";
      results.push_back(std::move(tooLarge));
      continue;
    }
    if (strcmp(call.name, "read_ranges") == 0) {
      results.push_back(runReadRanges(call.arguments));
    } else if (strcmp(call.name, "list_chapters") == 0) {
      ToolOutput output;
      output.text = runListChapters();
      results.push_back(std::move(output));
    } else {
      LOG_ERR("AI", "Unknown tool call: %s", call.name);
      ToolOutput unknown;
      unknown.text = R"({"error":"unknown_tool"})";
      results.push_back(std::move(unknown));
    }
  }
  return true;
}

std::string ToolRunner::runListChapters() const {
  JsonDocument doc;
  JsonArray chapters = doc["chapters"].to<JsonArray>();
  const uint32_t count =
      std::min(static_cast<uint32_t>(digest.chapterCount()), static_cast<uint32_t>(boundary.chapterLimit) + 1);
  for (uint16_t i = 0; i < count && i < limits.maxChaptersListed; ++i) {
    bookdigest::ChapterInfo info;
    if (!digest.chapter(i, info)) continue;
    JsonObject entry = chapters.add<JsonObject>();
    entry["index"] = i;
    entry["title"] = info.title;
    entry["chars"] = i == boundary.chapterLimit ? std::min(info.charCount, boundary.charOffset) : info.charCount;
    // Marks where the reader is, so the model does not start from chapter 0.
    if (i == boundary.chapterLimit) entry["current"] = true;
    if (doc.overflowed()) break;
  }
  if (doc.overflowed()) return R"({"error":"out_of_memory"})";
  if (count > limits.maxChaptersListed) doc["truncated"] = true;
  std::string out;
  serializeJson(doc, out);
  return out;
}

ToolOutput ToolRunner::runReadRanges(const char* arguments) {
  ToolOutput output;
  output.text = R"({"error":"bad_arguments"})";
  JsonDocument request;
  if (deserializeJson(request, arguments) != DeserializationError::Ok) return output;
  const JsonArray ranges = request["ranges"].as<JsonArray>();
  if (ranges.isNull() || ranges.size() == 0) return output;

#ifdef ARDUINO
  PsramAllocator psramAllocator;
  JsonDocument doc(HalMemory::getPsramHeap().totalBytes > 0 ? static_cast<ArduinoJson::Allocator*>(&psramAllocator)
                                                            : ArduinoJson::detail::DefaultAllocator::instance());
#else
  JsonDocument doc;
#endif
  JsonArray blocks = doc["ranges"].to<JsonArray>();
  size_t totalBytes = 0;
  bool outOfMemory = false;
  size_t used = 0;
  for (const JsonObject range : ranges) {
    if (used == limits.maxRangesPerCall) break;
    ++used;
    // The model chooses these numbers, so validate before narrowing: a value
    // that wrapped would silently address a different chapter or range.
    const JsonVariant chapterValue = range["chapter"];
    const JsonVariant startValue = range["start"];
    const JsonVariant endValue = range["end"];
    if (!chapterValue.is<int64_t>() || !startValue.is<uint64_t>() || !endValue.is<uint64_t>()) {
      JsonObject block = blocks.add<JsonObject>();
      block["error"] = "bad_arguments";
      continue;
    }
    const int64_t chapterNumber = chapterValue.as<int64_t>();
    const uint64_t startNumber = startValue.as<uint64_t>();
    const uint64_t endNumber = endValue.as<uint64_t>();
    if (chapterNumber < 0 || chapterNumber > UINT16_MAX || startNumber > UINT32_MAX || endNumber > UINT32_MAX ||
        endNumber < startNumber) {
      JsonObject block = blocks.add<JsonObject>();
      block["error"] = "bad_arguments";
      continue;
    }
    const auto chapter = static_cast<uint16_t>(chapterNumber);
    const auto start = static_cast<uint32_t>(startNumber);
    const auto requestedEnd = static_cast<uint32_t>(endNumber);
    if (chapter >= digest.chapterCount()) {
      JsonObject block = blocks.add<JsonObject>();
      block["chapter"] = chapter;
      block["error"] = "no_such_chapter";
      continue;
    }
    if (isBeyond(boundary, chapter, start)) {
      JsonObject block = blocks.add<JsonObject>();
      block["chapter"] = chapter;
      block["start"] = start;
      block["error"] = "spoiler_limit";
      continue;
    }
    bookdigest::ChapterInfo info;
    if (!digest.chapter(chapter, info)) {
      JsonObject block = blocks.add<JsonObject>();
      block["chapter"] = chapter;
      block["error"] = "read_failed";
      continue;
    }
    const uint32_t boundedEnd = clampToBoundary(boundary, chapter, requestedEnd);
    uint32_t end = boundedEnd < start ? start : boundedEnd;
    // 64-bit arithmetic: start and end are both validated uint32_t, and their
    // difference is what the cap applies to.
    if (static_cast<uint64_t>(end) - start > limits.maxRangeChars) {
      end = static_cast<uint32_t>(static_cast<uint64_t>(start) + limits.maxRangeChars);
    }
    const size_t remaining = totalBytes < limits.maxResultBytes ? limits.maxResultBytes - totalBytes : 0;
    if (remaining == 0) {
      doc["truncated"] = true;
      break;
    }
    std::string text;
    if (!digest.readRange(chapter, start, end, text, remaining)) {
      JsonObject block = blocks.add<JsonObject>();
      block["chapter"] = chapter;
      block["error"] = "read_failed";
      continue;
    }
    totalBytes += text.size();
    JsonObject block = blocks.add<JsonObject>();
    block["chapter"] = chapter;
    block["start"] = start;
    const auto* cursor = reinterpret_cast<const unsigned char*>(text.c_str());
    uint32_t returnedChars = 0;
    while (*cursor != '\0') {
      utf8NextCodepoint(&cursor);
      ++returnedChars;
    }
    block["end"] = start + returnedChars;
    block["text"] = text;
    // The effective range is echoed so a truncated read is visible to the model
    // instead of looking like the chapter ended early.
    if (end < requestedEnd) block["clamped"] = true;
    if (doc.overflowed()) {
      outOfMemory = true;
      break;
    }
  }
  if (outOfMemory) {
    output.text = R"({"error":"out_of_memory"})";
    return output;
  }
  const size_t size = measureJson(doc);
  if (size > limits.maxResultBytes * 2) {
    output.text = R"({"error":"result_too_large"})";
    return output;
  }
#ifdef ARDUINO
  // Large replies are serialized straight into PSRAM: the text is then never
  // copied through internal RAM on its way into the request.
  if (HalMemory::getPsramHeap().totalBytes > 0 && size >= 8 * 1024) {
    auto buffer = HalMemory::allocatePsram(size + 1);
    if (!buffer) {
      output.text = R"({"error":"out_of_memory"})";
      return output;
    }
    BufferSink sink(buffer.get(), size);
    serializeJson(doc, sink);
    if (sink.overflowed || sink.used != size) {
      output.text = R"({"error":"serialize_failed"})";
      return output;
    }
    buffer[size] = '\0';
    output.psram = std::shared_ptr<uint8_t[]>(std::move(buffer));
    output.psramSize = size;
    output.text.clear();
    return output;
  }
#endif
  output.text.reserve(size);
  serializeJson(doc, output.text);
  return output;
}

}  // namespace ai
