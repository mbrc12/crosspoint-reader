#include "AiModelClient.h"

#include <Logging.h>
#include <Memory.h>
#include <SecureHttpClient.h>
#include <TrustedRoots.h>

#include <cstring>
#include <string>

#include "WifiPowerSaveGuard.h"

namespace {
constexpr size_t MAX_RESPONSE_BYTES = 512 * 1024;
constexpr uint32_t NETWORK_TIMEOUT_MS = 30000;
}  // namespace

AiModelClient::Result AiModelClient::list(const AiConfiguration& configuration,
                                          const ModelListParser::ModelCallback onModel, void* const modelContext,
                                          const AbortCallback shouldAbort, void* const abortContext, int& httpStatus) {
  httpStatus = 0;
  if (strnlen(configuration.apiKey, sizeof(configuration.apiKey)) == sizeof(configuration.apiKey) ||
      strpbrk(configuration.apiKey, "\r\n"))
    return Result::NotConfigured;
  std::string url;
  switch (configuration.provider) {
    case AiProvider::None:
      return Result::NotConfigured;
    case AiProvider::OpenCode:
      url = "https://opencode.ai/inference/go/v1/models";
      break;
    case AiProvider::OpenAiApi:
      url = "https://api.openai.com/v1/models";
      break;
    case AiProvider::Anthropic:
      url = "https://api.anthropic.com/v1/models?limit=1000";
      break;
    case AiProvider::OpenAiCompatible:
      if (strnlen(configuration.endpoint, sizeof(configuration.endpoint)) == sizeof(configuration.endpoint) ||
          strncmp(configuration.endpoint, "https://", 8) != 0 || strpbrk(configuration.endpoint, "\r\n?#")) {
        return Result::InvalidEndpoint;
      }
      url = configuration.endpoint;
      while (!url.empty() && url.back() == '/') url.pop_back();
      url += "/models";
      break;
    case AiProvider::OpenAiChatGpt:
      return Result::Unsupported;
  }
  if (configuration.provider != AiProvider::OpenAiCompatible && configuration.apiKey[0] == '\0') {
    return Result::NotConfigured;
  }
  auto parser = makeUniqueNoThrow<ModelListParser>(ModelListParser::Format::OpenAiCompatible, onModel, modelContext);
  if (!parser) {
    LOG_ERR("AI", "Out of memory allocating model list parser");
    return Result::OutOfMemory;
  }
  WifiPowerSaveGuard powerGuard;
  freeink::SecureHttpClient http;
  http.setCACert(aiTrustedRoots);
  http.setTimeout(NETWORK_TIMEOUT_MS);
  http.setUserAgent("CrossPoint-AI");
  if (!http.begin(url)) return Result::InvalidEndpoint;
  const auto abort = [shouldAbort, abortContext]() { return shouldAbort && shouldAbort(abortContext); };
  if (!http.connect(abort)) return abort() ? Result::Cancelled : Result::NetworkError;
  if (configuration.apiKey[0]) {
    if (configuration.provider == AiProvider::Anthropic) {
      http.addHeader("x-api-key", configuration.apiKey);
    } else {
      http.addHeader("Authorization", std::string("Bearer ") + configuration.apiKey);
    }
  }
  if (configuration.provider == AiProvider::Anthropic) http.addHeader("anthropic-version", "2023-06-01");
  size_t bytes = 0;
  bool overflow = false;
  const int status = http.GET(
      [&](const uint8_t* data, const size_t length) {
        if (length > MAX_RESPONSE_BYTES - bytes) {
          overflow = true;
          return false;
        }
        bytes += length;
        return parser->feed(reinterpret_cast<const char*>(data), length);
      },
      abort);
  httpStatus = status > 0 ? status : 0;
  if (abort()) return Result::Cancelled;
  if (status <= 0) return Result::NetworkError;
  if (status < 200 || status >= 300) return Result::HttpError;
  if (overflow || !http.responseComplete() || !parser->complete()) return Result::InvalidResponse;
  return Result::Ok;
}
