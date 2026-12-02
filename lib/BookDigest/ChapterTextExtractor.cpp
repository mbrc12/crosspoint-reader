#include "ChapterTextExtractor.h"

#include <Epub/VisibleTextUtils.h>
#include <Epub/htmlEntities.h>
#include <Logging.h>
#include <Memory.h>
#include <expat.h>

#include <cstring>
#include <string>

namespace bookdigest {
namespace {
struct State {
  ChapterTextExtractor::Sink sink = nullptr;
  void* context = nullptr;
  bool insideBody = false;
  int nonVisibleDepth = 0;
  bool stopped = false;
  bool produced = false;
};

void XMLCALL onStart(void* userData, const XML_Char* name, const XML_Char**) {
  auto& state = *static_cast<State*>(userData);
  if (strcasecmp(name, "body") == 0) state.insideBody = true;
  if (state.insideBody && (state.nonVisibleDepth > 0 || VisibleTextUtils::isNonVisibleElement(name))) {
    state.nonVisibleDepth++;
  }
}

void XMLCALL onEnd(void* userData, const XML_Char* name) {
  auto& state = *static_cast<State*>(userData);
  if (state.insideBody && (state.nonVisibleDepth > 0 || VisibleTextUtils::isNonVisibleElement(name))) {
    if (state.nonVisibleDepth > 0) state.nonVisibleDepth--;
  }
  if (strcasecmp(name, "body") == 0) state.insideBody = false;
}

void emit(State& state, const char* text, const size_t length) {
  if (state.stopped || length == 0) return;
  state.produced = true;
  if (state.sink == nullptr || !state.sink(state.context, text, length)) state.stopped = true;
}

void XMLCALL onText(void* userData, const XML_Char* s, const int len) {
  auto& state = *static_cast<State*>(userData);
  if (!state.insideBody || state.nonVisibleDepth > 0) return;
  emit(state, s, static_cast<size_t>(len));
}

// Expat hands named HTML entities it cannot resolve to the expand handler. The
// page parser expands them before counting codepoints, so the digest must too,
// or every offset after the first entity drifts.
void XMLCALL onDefaultExpand(void* userData, const XML_Char* s, const int len) {
  auto& state = *static_cast<State*>(userData);
  if (!state.insideBody || state.nonVisibleDepth > 0) return;
  if (len >= 3 && s[0] == '&' && s[len - 1] == ';') {
    const char* value = lookupHtmlEntity(s, static_cast<size_t>(len));
    if (value != nullptr) {
      emit(state, value, strlen(value));
    } else {
      emit(state, s, static_cast<size_t>(len));
    }
  }
}

// Expat reports references to undeclared entities only through this handler;
// without it a bare &mdash; aborts the parse with XML_ERROR_UNDEFINED_ENTITY.
void XMLCALL onSkippedEntity(void* userData, const XML_Char* name, const int isParameterEntity) {
  auto& state = *static_cast<State*>(userData);
  if (isParameterEntity || !state.insideBody || state.nonVisibleDepth > 0 || name == nullptr) return;
  const std::string reference = std::string("&") + name + ";";
  const char* value = lookupHtmlEntity(reference.c_str(), reference.size());
  if (value != nullptr) {
    emit(state, value, strlen(value));
  } else {
    emit(state, reference.c_str(), reference.size());
  }
}

class Parser final : public ChapterTextExtractor::Stream {
 public:
  Parser(ChapterTextExtractor::Sink sink, void* context) {
    parser = XML_ParserCreate(nullptr);
    if (parser == nullptr) return;
    state.sink = sink;
    state.context = context;
    XML_SetUserData(parser, &state);
    XML_SetElementHandler(parser, onStart, onEnd);
    XML_SetCharacterDataHandler(parser, onText);
    XML_SetDefaultHandlerExpand(parser, onDefaultExpand);
    XML_SetSkippedEntityHandler(parser, onSkippedEntity);
  }
  ~Parser() override {
    if (parser != nullptr) XML_ParserFree(parser);
  }

  bool feed(const char* data, const size_t length, const bool final) override {
    if (parser == nullptr) return false;
    if (XML_Parse(parser, data, static_cast<int>(length), final ? XML_TRUE : XML_FALSE) == XML_STATUS_ERROR) {
      LOG_ERR("AIDG", "Chapter HTML stopped at line %lu: %s", XML_GetCurrentLineNumber(parser),
              XML_ErrorString(XML_GetErrorCode(parser)));
      failed = true;
      return false;
    }
    return true;
  }
  // A truncated chapter still yielded usable text, so a parse error is
  // reported through feed() but does not invalidate what was collected.
  bool ok() const override { return parser != nullptr && !failed; }
  bool produced() const { return state.produced; }

 private:
  XML_Parser parser = nullptr;
  State state;
  bool failed = false;
};
}  // namespace

ChapterTextExtractor::Stream* ChapterTextExtractor::create(const Sink sink, void* const context) {
  if (sink == nullptr) return nullptr;
  auto parser = makeUniqueNoThrow<Parser>(sink, context);
  return parser.release();
}

void ChapterTextExtractor::destroy(Stream* stream) { delete stream; }

bool ChapterTextExtractor::extract(const char* html, const size_t length, const Sink sink, void* const context) {
  if (html == nullptr || length == 0) return false;
  Stream* stream = create(sink, context);
  if (stream == nullptr) return false;
  const bool fed = stream->feed(html, length, true);
  const bool healthy = stream->ok();
  const bool produced = static_cast<Parser*>(stream)->produced();
  destroy(stream);
  // A truncated chapter still yields usable text, which is what the digest
  // needs; the caller only loses the tail.
  return fed && (healthy || produced);
}

}  // namespace bookdigest
