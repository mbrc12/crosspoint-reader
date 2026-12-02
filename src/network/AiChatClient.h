#pragma once

#include <AiConfiguration.h>
#include <AiProtocol.h>
#include <AiStreamDecoder.h>
#include <AiToolCalls.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ai {
struct ToolResult;
}

// Streams one chat turn, executing the tool calls the model asks for and
// repeating the request until it answers in text. Provider differences live in
// ai::Protocol, so nothing here branches on the provider.
class AiChatClient {
 public:
  enum class Result {
    Ok,
    NotConfigured,
    InvalidRequest,
    OutOfMemory,
    NetworkError,
    HttpError,
    InvalidResponse,
    ToolRoundsExceeded,
    Cancelled,
  };
  using AbortCallback = bool (*)(void* context);
  static constexpr uint8_t MAX_TOOL_ROUNDS = 64;

  // Answers the calls a reply asked for. Passed in rather than reaching for the
  // book digest, so this client stays free of the storage layer.
  struct ToolHandler {
    bool (*run)(void* context, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) = nullptr;
    void* context = nullptr;
  };

  // A handler with no `run` disables tool declarations. Tool rounds are appended
  // as the turn proceeds; the caller's history is left untouched.
  static Result converse(const AiConfiguration& configuration, ai::Request& request,
                         AiStreamDecoder::DeltaCallback onDelta, void* deltaContext, const ToolHandler& tools,
                         AbortCallback shouldAbort, void* abortContext, int& httpStatus);
};
