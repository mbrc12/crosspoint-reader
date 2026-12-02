#pragma once

#include <AiConfiguration.h>
#include <ArduinoJson.h>
#include <SecureHttpClient.h>

#include <memory>
#include <string>
#include <vector>

#include "AiStreamDecoder.h"
#include "AiToolCalls.h"

// Uniform provider surface. Everything that differs between an OpenAI-style
// Chat Completions endpoint and the Anthropic Messages API lives behind this
// table: URL, headers, request body, stream dialect, tool-call dialect, and the
// shape of the messages that carry tool results back. Callers (the chat client
// and the tool runner) never branch on the provider.
namespace ai {

struct ToolResult {
  std::string callId;
  std::string name;
  std::string content;
  bool isError = false;
  // When populated, the result bytes live in PSRAM until the turn ends.
  std::shared_ptr<uint8_t[]> psramContent;
  size_t psramSize = 0;

  const char* text() const {
    return psramContent ? reinterpret_cast<const char*>(psramContent.get()) : content.c_str();
  }
  size_t textSize() const { return psramContent ? psramSize : content.size(); }
};

struct ToolCall {
  std::string id;
  std::string name;
  std::string arguments;
};

struct ToolRound {
  std::vector<ToolCall> calls;
  std::vector<ToolResult> results;
};

struct Message {
  bool fromUser = false;
  std::string text;
};

struct Request {
  std::string system;
  // Text turns, oldest first. Tool rounds follow them: a chat turn is history,
  // then zero or more tool rounds, then the next assistant reply.
  std::vector<Message> messages;
  std::vector<ToolRound> rounds;
  const char* sessionId = nullptr;
  bool allowTools = true;
};

struct Protocol {
  const char* name;
  AiStreamDecoder::Format stream;
  AiToolCalls::Format tools;
  // Absolute URL for a chat request, given the configured device settings.
  std::string (*chatUrl)(const AiConfiguration&);
  void (*applyHeaders)(freeink::SecureHttpClient&, const AiConfiguration&, const char* sessionId);
  // Fills model, messages, tool declarations and protocol-specific limits.
  void (*buildBody)(JsonDocument&, const AiConfiguration&, const Request&);
};

// The protocol for a provider, or nullptr when the provider has no chat path.
const Protocol* protocolFor(AiProvider provider);

// Tool declarations, identical in meaning across protocols; each protocol maps
// them into its own schema field. Returns false when tools do not fit.
bool addToolDeclarations(JsonDocument& doc, bool anthropicSchema);

}  // namespace ai
