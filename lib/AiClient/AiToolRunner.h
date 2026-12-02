#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "AiToolCalls.h"

namespace bookdigest {
class BookDigest;
}

namespace ai {

// What the model may see of the book. Everything at or beyond the limit is
// refused, so a tool call cannot leak text the reader has not reached.
struct Boundary {
  uint16_t chapterLimit = 0;
  uint32_t charOffset = 0;
};

struct ToolLimits {
  // Per range, per call, and per round. These bound the request body that
  // carries the results, which must fit beside the TLS session.
  uint32_t maxRangeChars = 4000;
  size_t maxRangesPerCall = 2;
  size_t maxResultBytes = 9000;
  // Larger devices raise these so one call can carry many ranges.
  size_t maxChaptersListed = 200;
};

// One tool reply. Large replies are serialized straight into a PSRAM buffer, so
// book text never has to pass through internal RAM on the way to the request.
struct ToolOutput {
  std::string text;
  std::shared_ptr<uint8_t[]> psram;
  size_t psramSize = 0;

  const char* data() const { return psram ? reinterpret_cast<const char*>(psram.get()) : text.c_str(); }
  size_t size() const { return psram ? psramSize : text.size(); }
};

// Executes the calls a reply asked for against the book's digest. Results are
// plain JSON in the order the calls arrived; unknown or malformed calls produce
// an error result rather than failing the turn.
class ToolRunner {
 public:
  ToolRunner(bookdigest::BookDigest& digest, Boundary boundary, ToolLimits limits = {});

  bool run(const AiToolCalls& calls, std::vector<ToolOutput>& results);
  // True to run tool rounds at all; the boundary always applies.
  void setBoundary(const Boundary value) { boundary = value; }

 private:
  ToolOutput runReadRanges(const char* arguments);
  std::string runListChapters() const;

  bookdigest::BookDigest& digest;
  Boundary boundary;
  ToolLimits limits;
};

}  // namespace ai
