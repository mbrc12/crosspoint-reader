#pragma once

#include <AiStreamDecoder.h>

#include <cstddef>
#include <cstdint>

#include "AiConfiguration.h"

class AiChatClient {
 public:
  enum class Role : uint8_t { User, Assistant };
  struct Message {
    Role role;
    const char* text;
  };
  struct Request {
    const char* system;
    const Message* messages;
    size_t messageCount;
    const char* sessionId;
  };
  enum class Result {
    Ok,
    NotConfigured,
    Unsupported,
    InvalidRequest,
    OutOfMemory,
    NetworkError,
    HttpError,
    InvalidResponse,
    Cancelled
  };
  using AbortCallback = bool (*)(void* context);

  // The caller owns request strings and callback context for this synchronous request.
  static Result stream(const AiConfiguration& configuration, const Request& request,
                       AiStreamDecoder::DeltaCallback onDelta, void* deltaContext, AbortCallback shouldAbort,
                       void* abortContext, int& httpStatus);
};
