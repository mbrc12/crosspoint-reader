#pragma once

#include <cstddef>

namespace bookdigest {

// Streams a chapter's visible text in the same order and with the same entity
// expansion as ChapterHtmlSlimParser counts codepoints, so the digest's
// chapter-relative offsets line up with Page::visibleTextOffset.
//
// Only real character data inside <body> is emitted. Synthetic text (image alt,
// table scaffolding) is not, because the page parser does not count it either.
class ChapterTextExtractor {
 public:
  // Return false from the sink to stop early.
  using Sink = bool (*)(void* context, const char* text, size_t length);

  // Incremental parsing, so a chapter never has to be held in RAM whole.
  class Stream {
   public:
    virtual ~Stream() = default;
    virtual bool feed(const char* data, size_t length, bool final) = 0;
    virtual bool ok() const = 0;
  };

  static Stream* create(Sink sink, void* context);
  static void destroy(Stream* stream);

  // Convenience for buffers that already fit in memory.
  static bool extract(const char* html, size_t length, Sink sink, void* context);
};

}  // namespace bookdigest
