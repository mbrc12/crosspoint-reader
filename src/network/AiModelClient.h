#pragma once

#include <ModelListParser.h>

#include "AiConfiguration.h"

class AiModelClient {
 public:
  enum class Result {
    Ok,
    NotConfigured,
    Unsupported,
    InvalidEndpoint,
    OutOfMemory,
    NetworkError,
    HttpError,
    InvalidResponse,
    Cancelled
  };
  using AbortCallback = bool (*)(void* context);

  // The caller owns the configuration and callback context for this synchronous request.
  static Result list(const AiConfiguration& configuration, ModelListParser::ModelCallback onModel, void* modelContext,
                     AbortCallback shouldAbort, void* abortContext, int& httpStatus);
};
