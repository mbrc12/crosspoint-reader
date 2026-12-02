#pragma once

#include <cstddef>
#include <cstdint>

// Collects the tool calls a streamed reply asks for. The stream decoder hands
// over each complete SSE event payload; this class understands the two
// dialects' tool-call shapes and assembles the arguments, which arrive as
// fragments in both of them.
//
// Bounded on purpose: arguments are capped per call and calls per turn, because
// the assembled request that carries the tool results has to fit in RAM beside
// the TLS session.
class AiToolCalls {
 public:
  enum class Format : uint8_t { OpenAi, Anthropic };
  static constexpr size_t MAX_CALLS = 16;
  static constexpr size_t MAX_NAME_BYTES = 32;
  static constexpr size_t MAX_ID_BYTES = 48;
  static constexpr size_t MAX_ARGUMENT_BYTES = 1536;

  struct Call {
    char id[MAX_ID_BYTES + 1] = {};
    char name[MAX_NAME_BYTES + 1] = {};
    char arguments[MAX_ARGUMENT_BYTES + 1] = {};
    size_t argumentBytes = 0;
    bool truncated = false;
  };

  void reset();
  // One complete event payload (the JSON after "data:"). Returns false only on
  // malformed JSON in an event that was expected to carry tool data.
  bool feed(Format format, const char* json, size_t length);

  size_t count() const { return callCount; }
  const Call& call(size_t index) const { return calls[index]; }

 private:
  Call* callForId(const char* id);
  Call* openAiCallForIndex(int16_t index);
  Call* anthropicCallForBlock(int16_t index);
  Call* append();

  Call calls[MAX_CALLS];
  size_t callCount = 0;
  int16_t openAiIndexes[MAX_CALLS] = {};
  int16_t anthropicBlocks[MAX_CALLS] = {};
};
