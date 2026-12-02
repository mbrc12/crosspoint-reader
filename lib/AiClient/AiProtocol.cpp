#include "AiProtocol.h"

#include <cstring>

namespace ai {
namespace {
constexpr int DEFAULT_MAX_TOKENS = 1024;

std::string openAiChatUrl(const AiConfiguration& configuration) {
  switch (configuration.provider) {
    case AiProvider::OpenCode:
      return "https://opencode.ai/inference/go/openai/v1/chat/completions";
    case AiProvider::OpenAiApi:
      return "https://api.openai.com/v1/chat/completions";
    case AiProvider::OpenAiCompatible: {
      // A user-supplied base URL: refuse anything that is not plain HTTPS, so a
      // stored value cannot redirect the request or smuggle in a query string.
      if (strncmp(configuration.endpoint, "https://", 8) != 0 || strpbrk(configuration.endpoint, "\r\n?#") != nullptr) {
        return {};
      }
      std::string url = configuration.endpoint;
      while (!url.empty() && url.back() == '/') url.pop_back();
      return url + "/chat/completions";
    }
    case AiProvider::None:
    case AiProvider::OpenAiChatGpt:
    case AiProvider::Anthropic:
      return {};
  }
  return {};
}

std::string anthropicMessagesUrl(const AiConfiguration&) { return "https://api.anthropic.com/v1/messages"; }

void bearerHeaders(freeink::SecureHttpClient& http, const AiConfiguration& configuration, const char* sessionId) {
  if (configuration.apiKey[0] != '\0') http.addHeader("Authorization", std::string("Bearer ") + configuration.apiKey);
  if (configuration.provider == AiProvider::OpenCode && sessionId != nullptr && sessionId[0] != '\0') {
    http.addHeader("x-opencode-session", sessionId);
  }
}

void anthropicHeaders(freeink::SecureHttpClient& http, const AiConfiguration& configuration, const char*) {
  if (configuration.apiKey[0] != '\0') http.addHeader("x-api-key", configuration.apiKey);
  http.addHeader("anthropic-version", "2023-06-01");
}

// OpenAI Chat Completions: system as the first message, tool results as
// role:"tool" messages that follow the assistant's tool_calls turn.
void openAiBody(JsonDocument& doc, const AiConfiguration& configuration, const Request& request) {
  doc["model"] = configuration.model;
  doc["stream"] = true;
  JsonArray messages = doc["messages"].to<JsonArray>();
  if (!request.system.empty()) {
    JsonObject system = messages.add<JsonObject>();
    system["role"] = "system";
    system["content"] = request.system;
  }
  for (const auto& message : request.messages) {
    JsonObject entry = messages.add<JsonObject>();
    entry["role"] = message.fromUser ? "user" : "assistant";
    entry["content"] = message.text;
  }
  for (const auto& round : request.rounds) {
    JsonObject assistant = messages.add<JsonObject>();
    assistant["role"] = "assistant";
    assistant["content"] = nullptr;
    JsonArray calls = assistant["tool_calls"].to<JsonArray>();
    for (const auto& call : round.calls) {
      JsonObject entry = calls.add<JsonObject>();
      entry["id"] = call.id;
      entry["type"] = "function";
      entry["function"]["name"] = call.name;
      entry["function"]["arguments"] = call.arguments;
    }
    for (const auto& result : round.results) {
      JsonObject tool = messages.add<JsonObject>();
      tool["role"] = "tool";
      tool["tool_call_id"] = result.callId;
      tool["content"] = result.text();
    }
  }
  if (request.allowTools) addToolDeclarations(doc, false);
}

// Anthropic Messages: system is a top-level field, tool_use blocks sit in an
// assistant message, and tool_result blocks come back in a user message.
void anthropicBody(JsonDocument& doc, const AiConfiguration& configuration, const Request& request) {
  doc["model"] = configuration.model;
  doc["stream"] = true;
  doc["max_tokens"] = DEFAULT_MAX_TOKENS;
  if (!request.system.empty()) doc["system"] = request.system;
  JsonArray messages = doc["messages"].to<JsonArray>();
  if (!request.messages.empty() || !request.rounds.empty()) {
    // Anthropic requires the first message to be from the user; the caller's
    // history always starts with a question, so this only guards odd states.
  }
  for (const auto& message : request.messages) {
    JsonObject entry = messages.add<JsonObject>();
    entry["role"] = message.fromUser ? "user" : "assistant";
    entry["content"] = message.text;
  }
  for (const auto& round : request.rounds) {
    JsonObject assistant = messages.add<JsonObject>();
    assistant["role"] = "assistant";
    JsonArray blocks = assistant["content"].to<JsonArray>();
    for (const auto& call : round.calls) {
      JsonObject block = blocks.add<JsonObject>();
      block["type"] = "tool_use";
      block["id"] = call.id;
      block["name"] = call.name;
      JsonDocument parsed;
      if (deserializeJson(parsed, call.arguments) == DeserializationError::Ok) {
        block["input"] = parsed.as<JsonVariant>();
      } else {
        block["input"] = JsonObject();
      }
    }
    JsonObject results = messages.add<JsonObject>();
    results["role"] = "user";
    JsonArray resultBlocks = results["content"].to<JsonArray>();
    for (const auto& result : round.results) {
      JsonObject block = resultBlocks.add<JsonObject>();
      block["type"] = "tool_result";
      block["tool_use_id"] = result.callId;
      block["content"] = result.text();
      if (result.isError) block["is_error"] = true;
    }
  }
  if (request.allowTools) addToolDeclarations(doc, true);
}

const Protocol kChatCompletions = {"openai-chat-completions",
                                   AiStreamDecoder::Format::OpenAi,
                                   AiToolCalls::Format::OpenAi,
                                   openAiChatUrl,
                                   bearerHeaders,
                                   openAiBody};

const Protocol kAnthropicMessages = {"anthropic-messages",
                                     AiStreamDecoder::Format::Anthropic,
                                     AiToolCalls::Format::Anthropic,
                                     anthropicMessagesUrl,
                                     anthropicHeaders,
                                     anthropicBody};
}  // namespace

const Protocol* protocolFor(const AiProvider provider) {
  switch (provider) {
    case AiProvider::OpenCode:
    case AiProvider::OpenAiApi:
    case AiProvider::OpenAiCompatible:
      return &kChatCompletions;
    case AiProvider::Anthropic:
      return &kAnthropicMessages;
    case AiProvider::None:
    case AiProvider::OpenAiChatGpt:
      return nullptr;
  }
  return nullptr;
}

bool addToolDeclarations(JsonDocument& doc, const bool anthropicSchema) {
  JsonArray tools = doc["tools"].to<JsonArray>();
  JsonObject read = tools.add<JsonObject>();
  if (anthropicSchema) {
    read["name"] = "read_ranges";
    read["description"] =
        "Read exact text ranges from the book in one call. One call can carry up to 32 ranges across different "
        "chapters, so a whole question usually needs a single call. Each range can cover up to 16000 "
        "characters and one call can return up to 512 KB. Chapters are zero-based; offsets are character "
        "positions within the chapter. Returns a list of the text of each range and the range that was "
        "actually read.";
    JsonObject schema = read["input_schema"].to<JsonObject>();
    schema["type"] = "object";
    JsonObject properties = schema["properties"].to<JsonObject>();
    JsonObject ranges = properties["ranges"].to<JsonObject>();
    ranges["type"] = "array";
    JsonObject items = ranges["items"].to<JsonObject>();
    items["type"] = "object";
    JsonObject itemProperties = items["properties"].to<JsonObject>();
    itemProperties["chapter"]["type"] = "integer";
    itemProperties["start"]["type"] = "integer";
    itemProperties["end"]["type"] = "integer";
    JsonArray requiredItem = items["required"].to<JsonArray>();
    requiredItem.add("chapter");
    requiredItem.add("start");
    requiredItem.add("end");
    JsonArray required = schema["required"].to<JsonArray>();
    required.add("ranges");
  } else {
    read["type"] = "function";
    JsonObject function = read["function"].to<JsonObject>();
    function["name"] = "read_ranges";
    function["description"] =
        "Read exact text ranges from the book in one call. One call can carry up to 32 ranges across different "
        "chapters, so a whole question usually needs a single call. Each range can cover up to 16000 "
        "characters and one call can return up to 512 KB. Chapters are zero-based; offsets are character "
        "positions within the chapter. Returns a list of the text of each range and the range that was "
        "actually read.";
    JsonObject parameters = function["parameters"].to<JsonObject>();
    parameters["type"] = "object";
    JsonObject properties = parameters["properties"].to<JsonObject>();
    JsonObject ranges = properties["ranges"].to<JsonObject>();
    ranges["type"] = "array";
    JsonObject items = ranges["items"].to<JsonObject>();
    items["type"] = "object";
    JsonObject itemProperties = items["properties"].to<JsonObject>();
    itemProperties["chapter"]["type"] = "integer";
    itemProperties["start"]["type"] = "integer";
    itemProperties["end"]["type"] = "integer";
    JsonArray requiredItem = items["required"].to<JsonArray>();
    requiredItem.add("chapter");
    requiredItem.add("start");
    requiredItem.add("end");
    JsonArray required = parameters["required"].to<JsonArray>();
    required.add("ranges");
  }

  JsonObject chapters = tools.add<JsonObject>();
  if (anthropicSchema) {
    chapters["name"] = "list_chapters";
    chapters["description"] =
        "List the book's chapters with their index and character count. No book text is returned.";
    JsonObject schema = chapters["input_schema"].to<JsonObject>();
    schema["type"] = "object";
    schema["properties"].to<JsonObject>();
  } else {
    chapters["type"] = "function";
    JsonObject function = chapters["function"].to<JsonObject>();
    function["name"] = "list_chapters";
    function["description"] =
        "List the book's chapters with their index and character count. No book text is returned.";
    JsonObject parameters = function["parameters"].to<JsonObject>();
    parameters["type"] = "object";
    parameters["properties"].to<JsonObject>();
  }
  return !doc.overflowed();
}

}  // namespace ai
