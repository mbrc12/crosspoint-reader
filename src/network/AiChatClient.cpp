#include "AiChatClient.h"

#include <AiToolCalls.h>
#include <AiToolRunner.h>
#include <ArduinoJson.h>
#include <Logging.h>
#include <Memory.h>
#include <SecureHttpClient.h>
#include <TrustedRoots.h>

#ifdef ARDUINO
#include <HalMemory.h>
#include <esp_heap_caps.h>
#endif

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "WifiPowerSaveGuard.h"

namespace {
constexpr size_t MAX_RESPONSE_BYTES = 512 * 1024;
constexpr size_t MAX_INTERNAL_BODY_BYTES = 24576;
// The turn size follows free PSRAM rather than a fixed number. The reserve keeps
// the display, font and TLS working sets available; the turn budget is half of
// what remains because the JSON document and its serialized payload coexist
// briefly while the request is built.
constexpr size_t PSRAM_RESERVE_BYTES = 1024 * 1024;
constexpr size_t MIN_TURN_BYTES = 96 * 1024;
constexpr size_t MAX_TURN_BYTES = 4 * 1024 * 1024;
constexpr char OMITTED_RESULT[] = R"({"omitted":"earlier tool result removed to keep this turn within size"})";

size_t retainedBytes(const ai::Request& request) {
  size_t bytes = 0;
  for (const auto& round : request.rounds) {
    for (const auto& call : round.calls) bytes += call.id.size() + call.name.size() + call.arguments.size();
    for (const auto& result : round.results) {
      bytes += result.callId.size() + result.name.size() + result.textSize();
    }
  }
  return bytes;
}

// Oldest results are dropped first. The latest round always survives, so the
// request that answers the current question still carries its evidence.
void enforceTurnBudget(ai::Request& request, const size_t budget) {
  size_t bytes = retainedBytes(request);
  for (auto& round : request.rounds) {
    for (auto& result : round.results) {
      if (bytes <= budget) return;
      const size_t size = result.textSize();
      if (size <= sizeof(OMITTED_RESULT) - 1) continue;
      bytes -= size;
      // Free the PSRAM copy and leave the marker in the small string field.
      result.psramContent.reset();
      result.psramSize = 0;
      result.content = OMITTED_RESULT;
      bytes += result.content.size();
    }
  }
  while (bytes > budget && request.rounds.size() > 1) {
    const auto& oldest = request.rounds.front();
    for (const auto& call : oldest.calls) bytes -= call.id.size() + call.name.size() + call.arguments.size();
    for (const auto& result : oldest.results) bytes -= result.callId.size() + result.name.size() + result.textSize();
    request.rounds.erase(request.rounds.begin());
  }
}

// Builds a body sized for streaming. The document and the payload both live in
// PSRAM; the document is released before the request starts.

#ifdef ARDUINO
class PsramJsonAllocator final : public ArduinoJson::Allocator {
 public:
  void* allocate(size_t size) override { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  void deallocate(void* ptr) override { heap_caps_free(ptr); }
  void* reallocate(void* ptr, size_t size) override {
    return heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
};
#endif

// Account for JSON string escaping before constructing the document. The
// fixed allowance covers the tool schemas and protocol field names.
size_t encodedStringBytes(const std::string_view value) {
  size_t size = 2;
  for (const unsigned char c : value) {
    if (c < 0x20)
      size += 6;
    else if (c == '"' || c == '\\')
      size += 2;
    else
      ++size;
  }
  return size;
}

size_t requestBudget(const AiConfiguration& configuration, const ai::Request& request) {
  size_t bytes = 4096 + encodedStringBytes(configuration.model) + encodedStringBytes(request.system);
  for (const auto& message : request.messages) bytes += 64 + encodedStringBytes(message.text);
  for (const auto& round : request.rounds) {
    bytes += 32;
    for (const auto& call : round.calls) {
      bytes += 96 + encodedStringBytes(call.id) + encodedStringBytes(call.name) + encodedStringBytes(call.arguments);
    }
    for (const auto& result : round.results) {
      bytes += 80 + encodedStringBytes(result.callId) +
               encodedStringBytes(std::string_view(result.text(), result.textSize()));
    }
  }
  return bytes;
}
constexpr uint32_t NETWORK_TIMEOUT_MS = 30000;
constexpr unsigned MAX_ATTEMPTS = 3;

// One place for everything a streamed reply produces: text for the caller and
// tool calls for the loop. The decoder's delta and event callbacks both carry
// this pointer.
struct TurnSink {
  AiStreamDecoder::DeltaCallback onDelta = nullptr;
  void* deltaContext = nullptr;
  AiToolCalls calls;
  AiToolCalls::Format format = AiToolCalls::Format::OpenAi;
  bool emittedText = false;
};

bool forwardDelta(void* context, const char* text, const size_t length) {
  auto& sink = *static_cast<TurnSink*>(context);
  if (length > 0) sink.emittedText = true;
  return sink.onDelta == nullptr || sink.onDelta(sink.deltaContext, text, length);
}

bool collectEvent(void* context, const char* json, const size_t length) {
  auto& sink = *static_cast<TurnSink*>(context);
  return sink.calls.feed(sink.format, json, length);
}

// Header values reach the wire as "Name: value\r\n", so a carriage return or
// line feed inside a key would let it add headers of its own.
bool headerValueSafe(const char* value) { return value == nullptr || strpbrk(value, "\r\n") == nullptr; }

}  // namespace

AiChatClient::Result AiChatClient::converse(const AiConfiguration& configuration, ai::Request& request,
                                            const AiStreamDecoder::DeltaCallback onDelta, void* const deltaContext,
                                            const ToolHandler& tools, const AbortCallback shouldAbort,
                                            void* const abortContext, int& httpStatus) {
  httpStatus = 0;
  const ai::Protocol* protocol = ai::protocolFor(configuration.provider);
  if (protocol == nullptr) return Result::NotConfigured;
  if (configuration.model[0] == '\0' || onDelta == nullptr) return Result::InvalidRequest;
  if (!headerValueSafe(configuration.apiKey) || !headerValueSafe(request.sessionId)) {
    LOG_ERR("AI", "Rejecting a header value with a line break");
    return Result::InvalidRequest;
  }
  const std::string url = protocol->chatUrl(configuration);
  if (url.empty()) return Result::InvalidRequest;
  request.allowTools = tools.run != nullptr;
#ifdef ARDUINO
  const bool usePsram = HalMemory::getPsramHeap().totalBytes > 0;
  PsramJsonAllocator psramAllocator;
#else
  const bool usePsram = false;
#endif
  size_t turnBytes = MAX_INTERNAL_BODY_BYTES;
#ifdef ARDUINO
  if (usePsram) {
    const size_t free = HalMemory::getPsramHeap().freeBytes;
    const size_t usable = free > PSRAM_RESERVE_BYTES ? free - PSRAM_RESERVE_BYTES : 0;
    turnBytes = std::clamp(usable / 2, MIN_TURN_BYTES, MAX_TURN_BYTES);
  }
#endif
  const size_t maxBodyBytes = turnBytes;

  for (uint8_t round = 0; round <= MAX_TOOL_ROUNDS; ++round) {
    enforceTurnBudget(request, turnBytes);
    if (requestBudget(configuration, request) > maxBodyBytes) {
      LOG_ERR("AI", "Complete request exceeds the memory budget");
      return Result::OutOfMemory;
    }
#ifdef ARDUINO
    ArduinoJson::Allocator* allocator = usePsram ? static_cast<ArduinoJson::Allocator*>(&psramAllocator)
                                                 : ArduinoJson::detail::DefaultAllocator::instance();
    JsonDocument body(allocator);
#else
    JsonDocument body;
#endif
    protocol->buildBody(body, configuration, request);
    if (body.overflowed()) return Result::OutOfMemory;
    const size_t bodySize = measureJson(body);
    if (bodySize > maxBodyBytes) return Result::OutOfMemory;
#ifdef ARDUINO
    auto psramPayload = usePsram ? HalMemory::allocatePsram(bodySize + 1) : HalMemory::PsramBuffer{};
    auto internalPayload = usePsram ? std::unique_ptr<char[]>{} : makeUniqueNoThrow<char[]>(bodySize + 1);
    char* payload = usePsram ? reinterpret_cast<char*>(psramPayload.get()) : internalPayload.get();
#else
    auto internalPayload = makeUniqueNoThrow<char[]>(bodySize + 1);
    char* payload = internalPayload.get();
#endif
    if (!payload) return Result::OutOfMemory;
    if (serializeJson(body, payload, bodySize + 1) != bodySize) return Result::OutOfMemory;
    body.clear();

    // 16 calls with the maximum argument bytes would be tens of kilobytes, so
    // the sink lives on the heap rather than the loop task's stack.
    auto sinkOwner = makeUniqueNoThrow<TurnSink>();
    if (!sinkOwner) return Result::OutOfMemory;
    auto& sink = *sinkOwner;
    sink.onDelta = onDelta;
    sink.deltaContext = deltaContext;
    sink.format = protocol->tools;
    const auto abort = [shouldAbort, abortContext]() { return shouldAbort && shouldAbort(abortContext); };
    Result roundResult = Result::NetworkError;
    for (unsigned attempt = 0; attempt < MAX_ATTEMPTS; ++attempt) {
      sink.calls.reset();
      sink.emittedText = false;
      auto decoder = makeUniqueNoThrow<AiStreamDecoder>(protocol->stream, forwardDelta, &sink, collectEvent);
      if (!decoder) return Result::OutOfMemory;

      WifiPowerSaveGuard powerGuard;
      freeink::SecureHttpClient http;
      http.setCACert(aiTrustedRoots);
      http.setTimeout(NETWORK_TIMEOUT_MS);
      http.setUserAgent("CrossPoint-AI");
      if (!http.begin(url)) return Result::InvalidRequest;
      if (!http.connect(abort)) {
        if (abort()) return Result::Cancelled;
        httpStatus = 0;
        roundResult = Result::NetworkError;
      } else {
        protocol->applyHeaders(http, configuration, request.sessionId);
        http.addHeader("Content-Type", "application/json");
        http.addHeader("Accept", "text/event-stream");
        size_t received = 0;
        bool overflow = false;
        std::string errorBody;
        const int status = http.sendRequest(
            "POST", reinterpret_cast<const uint8_t*>(payload), bodySize,
            [&](const uint8_t* data, const size_t length) {
              if (length > MAX_RESPONSE_BYTES - received) {
                overflow = true;
                return false;
              }
              received += length;
              if (http.getStatus() < 200 || http.getStatus() >= 300) {
                constexpr size_t MAX_ERROR_BYTES = 1024;
                const size_t available = MAX_ERROR_BYTES - errorBody.size();
                errorBody.append(reinterpret_cast<const char*>(data), length < available ? length : available);
                return true;
              }
              return decoder->feed(reinterpret_cast<const char*>(data), length);
            },
            abort);
        httpStatus = status > 0 ? status : 0;
        if (abort() || decoder->cancelled()) return Result::Cancelled;
        if (status <= 0) {
          roundResult = Result::NetworkError;
        } else if (status < 200 || status >= 300) {
          JsonDocument error;
          if (deserializeJson(error, errorBody) == DeserializationError::Ok) {
            const char* type = error["error"]["type"] | "unknown";
            const char* code = error["error"]["code"] | "unknown";
            LOG_ERR("AI", "HTTP %d, provider error type=%s code=%s", status, type, code);
          }
          roundResult = Result::HttpError;
        } else if (overflow || !http.responseComplete() || !decoder->complete()) {
          LOG_ERR("AI", "Invalid stream: HTTP %d, bytes=%u, overflow=%d, HTTP complete=%d, SSE complete=%d", status,
                  static_cast<unsigned>(received), overflow, http.responseComplete(), decoder->complete());
          roundResult = Result::InvalidResponse;
        } else {
          roundResult = Result::Ok;
        }
        http.end();
      }
      if (roundResult == Result::Ok) break;
      // Never replay partial visible text, completed tool calls, or permanent
      // client errors. Retrying only this failed request preserves prior rounds.
      const bool transient = roundResult == Result::NetworkError || roundResult == Result::InvalidResponse ||
                             (roundResult == Result::HttpError && (httpStatus == 429 || httpStatus >= 500));
      if (!transient || sink.emittedText || attempt + 1 == MAX_ATTEMPTS) return roundResult;
      LOG_INF("AI", "Retrying request after failure, attempt %u", attempt + 2);
    }
    if (roundResult != Result::Ok) return roundResult;

    if (sink.calls.count() == 0) return Result::Ok;
    if (tools.run == nullptr) return Result::InvalidResponse;
    if (round == MAX_TOOL_ROUNDS) return Result::ToolRoundsExceeded;

    ai::ToolRound toolRound;
    toolRound.calls.reserve(sink.calls.count());
    for (size_t i = 0; i < sink.calls.count(); ++i) {
      const auto& call = sink.calls.call(i);
      toolRound.calls.push_back(ai::ToolCall{call.id, call.name, call.arguments});
    }
    std::vector<ai::ToolResult> results;
    if (!tools.run(tools.context, sink.calls, results)) return Result::InvalidResponse;
#ifdef ARDUINO
    if (usePsram) {
      for (auto& result : results) {
        if (result.psramContent) continue;
        const size_t size = result.content.size();
        auto buffer = HalMemory::allocatePsram(size + 1);
        if (!buffer) return Result::OutOfMemory;
        memcpy(buffer.get(), result.content.c_str(), size + 1);
        result.psramContent = std::shared_ptr<uint8_t[]>(std::move(buffer));
        result.psramSize = size;
        std::string().swap(result.content);
      }
    }
#endif
    toolRound.results = std::move(results);
    LOG_INF("AI", "Ran %u tool call(s) in round %u", static_cast<unsigned>(toolRound.results.size()),
            static_cast<unsigned>(round + 1));
    request.rounds.push_back(std::move(toolRound));
  }
  return Result::ToolRoundsExceeded;
}
