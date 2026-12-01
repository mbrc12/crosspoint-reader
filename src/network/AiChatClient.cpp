#include "AiChatClient.h"

#include <ArduinoJson.h>
#include <Logging.h>
#include <Memory.h>
#include <SecureHttpClient.h>
#include <TrustedRoots.h>

#include <cstring>
#include <string>

#include "WifiPowerSaveGuard.h"

namespace {
constexpr size_t MAX_MESSAGES = 16;
constexpr size_t MAX_INPUT_BYTES = 8192;
constexpr size_t MAX_RESPONSE_BYTES = 512 * 1024;
constexpr uint32_t NETWORK_TIMEOUT_MS = 30000;

bool safeHeaderValue(const char* value, const size_t maxLength) {
  if (!value) return false;
  const size_t length = strnlen(value, maxLength + 1);
  return length <= maxLength && !strpbrk(value, "\r\n");
}

const char* roleName(const AiChatClient::Role role) {
  switch (role) {
    case AiChatClient::Role::User:
      return "user";
    case AiChatClient::Role::Assistant:
      return "assistant";
  }
  return nullptr;
}
}  // namespace

AiChatClient::Result AiChatClient::stream(const AiConfiguration& configuration, const Request& request,
                                          const AiStreamDecoder::DeltaCallback onDelta, void* const deltaContext,
                                          const AbortCallback shouldAbort, void* const abortContext, int& httpStatus) {
  httpStatus = 0;
  if (!request.messages || request.messageCount == 0 || request.messageCount > MAX_MESSAGES || !onDelta ||
      configuration.model[0] == '\0' ||
      strnlen(configuration.model, sizeof(configuration.model)) == sizeof(configuration.model) ||
      !safeHeaderValue(configuration.apiKey, AiConfiguration::MAX_KEY_BYTES)) {
    return Result::InvalidRequest;
  }
  if (configuration.provider != AiProvider::OpenAiCompatible && configuration.apiKey[0] == '\0') {
    return Result::NotConfigured;
  }
  if (configuration.provider == AiProvider::OpenCode &&
      (!safeHeaderValue(request.sessionId, 128) || request.sessionId[0] == '\0'))
    return Result::InvalidRequest;

  size_t inputBytes = 0;
  if (request.system) {
    inputBytes = strnlen(request.system, MAX_INPUT_BYTES + 1);
    if (inputBytes > MAX_INPUT_BYTES) return Result::InvalidRequest;
  }
  for (size_t i = 0; i < request.messageCount; ++i) {
    if (!request.messages[i].text || !roleName(request.messages[i].role)) return Result::InvalidRequest;
    const size_t length = strnlen(request.messages[i].text, MAX_INPUT_BYTES + 1);
    if (length > MAX_INPUT_BYTES - inputBytes) return Result::InvalidRequest;
    inputBytes += length;
  }

  std::string url;
  AiStreamDecoder::Format format = AiStreamDecoder::Format::OpenAi;
  switch (configuration.provider) {
    case AiProvider::None:
      return Result::NotConfigured;
    case AiProvider::OpenCode:
      url = "https://opencode.ai/inference/go/openai/v1/chat/completions";
      break;
    case AiProvider::OpenAiApi:
      url = "https://api.openai.com/v1/chat/completions";
      break;
    case AiProvider::Anthropic:
      url = "https://api.anthropic.com/v1/messages";
      format = AiStreamDecoder::Format::Anthropic;
      break;
    case AiProvider::OpenAiCompatible:
      if (strnlen(configuration.endpoint, sizeof(configuration.endpoint)) == sizeof(configuration.endpoint) ||
          strncmp(configuration.endpoint, "https://", 8) != 0 || strpbrk(configuration.endpoint, "\r\n?#")) {
        return Result::InvalidRequest;
      }
      url = configuration.endpoint;
      while (!url.empty() && url.back() == '/') url.pop_back();
      url += "/chat/completions";
      break;
    case AiProvider::OpenAiChatGpt:
      return Result::Unsupported;
  }

  JsonDocument doc;
  doc["model"] = configuration.model;
  doc["stream"] = true;
  if (format == AiStreamDecoder::Format::Anthropic) {
    doc["max_tokens"] = 1024;
    if (request.system && request.system[0]) doc["system"] = request.system;
  }
  JsonArray messages = doc["messages"].to<JsonArray>();
  if (format == AiStreamDecoder::Format::OpenAi && request.system && request.system[0]) {
    JsonObject message = messages.add<JsonObject>();
    message["role"] = "system";
    message["content"] = request.system;
  }
  for (size_t i = 0; i < request.messageCount; ++i) {
    JsonObject message = messages.add<JsonObject>();
    message["role"] = roleName(request.messages[i].role);
    message["content"] = request.messages[i].text;
  }
  if (doc.overflowed()) return Result::OutOfMemory;
  const size_t bodySize = measureJson(doc);
  auto body = makeUniqueNoThrow<char[]>(bodySize + 1);
  if (!body || serializeJson(doc, body.get(), bodySize + 1) != bodySize) {
    LOG_ERR("AI", "Out of memory building request");
    return Result::OutOfMemory;
  }
  doc.clear();
  auto decoder = makeUniqueNoThrow<AiStreamDecoder>(format, onDelta, deltaContext);
  if (!decoder) {
    LOG_ERR("AI", "Out of memory allocating stream decoder");
    return Result::OutOfMemory;
  }
  WifiPowerSaveGuard powerGuard;
  freeink::SecureHttpClient http;
  http.setCACert(aiTrustedRoots);
  http.setTimeout(NETWORK_TIMEOUT_MS);
  http.setUserAgent("CrossPoint-AI");
  if (!http.begin(url)) return Result::InvalidRequest;
  const auto abort = [shouldAbort, abortContext]() { return shouldAbort && shouldAbort(abortContext); };
  if (!http.connect(abort)) return abort() ? Result::Cancelled : Result::NetworkError;
  if (configuration.apiKey[0]) {
    if (configuration.provider == AiProvider::Anthropic)
      http.addHeader("x-api-key", configuration.apiKey);
    else
      http.addHeader("Authorization", std::string("Bearer ") + configuration.apiKey);
  }
  if (configuration.provider == AiProvider::Anthropic) http.addHeader("anthropic-version", "2023-06-01");
  if (configuration.provider == AiProvider::OpenCode) http.addHeader("x-opencode-session", request.sessionId);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Accept", "text/event-stream");
  size_t received = 0;
  bool overflow = false;
  const int status = http.sendRequest(
      "POST", reinterpret_cast<const uint8_t*>(body.get()), bodySize,
      [&](const uint8_t* data, const size_t length) {
        if (length > MAX_RESPONSE_BYTES - received) {
          overflow = true;
          return false;
        }
        received += length;
        return decoder->feed(reinterpret_cast<const char*>(data), length);
      },
      abort);
  httpStatus = status > 0 ? status : 0;
  if (abort() || decoder->cancelled()) return Result::Cancelled;
  if (status <= 0) return Result::NetworkError;
  if (status < 200 || status >= 300) return Result::HttpError;
  if (overflow || !http.responseComplete() || !decoder->complete()) return Result::InvalidResponse;
  return Result::Ok;
}
