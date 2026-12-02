#include "ChatTranscript.h"

#include <ArduinoJson.h>

#include <cstring>

namespace aichat {
namespace {
constexpr char KEY_VERSION[] = "version";
constexpr char KEY_MESSAGES[] = "messages";
constexpr char KEY_ROLE[] = "role";
constexpr char KEY_TEXT[] = "text";
constexpr char ROLE_USER[] = "user";
constexpr char ROLE_ASSISTANT[] = "assistant";

size_t payloadBytes(const std::vector<Message>& messages) {
  size_t total = 0;
  for (const auto& message : messages) total += message.text.size();
  return total;
}
}  // namespace

void trim(std::vector<Message>& messages) {
  while (!messages.empty() && messages.size() > MAX_MESSAGES) messages.erase(messages.begin());
  while (!messages.empty() && payloadBytes(messages) > MAX_TOTAL_BYTES) messages.erase(messages.begin());
  if (!messages.empty() && messages.back().text.size() > MAX_MESSAGE_BYTES) {
    messages.back().text.resize(MAX_MESSAGE_BYTES);
  }
}

std::string serialize(const std::vector<Message>& messages) {
  JsonDocument doc;
  doc[KEY_VERSION] = VERSION;
  JsonArray array = doc[KEY_MESSAGES].to<JsonArray>();
  for (const auto& message : messages) {
    JsonObject entry = array.add<JsonObject>();
    entry[KEY_ROLE] = message.fromUser ? ROLE_USER : ROLE_ASSISTANT;
    entry[KEY_TEXT] = message.text;
    if (doc.overflowed()) return {};
  }
  std::string out;
  out.reserve(measureJson(doc));
  serializeJson(doc, out);
  if (out.size() > MAX_FILE_BYTES) return {};
  return out;
}

bool parse(const char* json, const size_t length, std::vector<Message>& messages) {
  messages.clear();
  if (json == nullptr || length == 0 || length > MAX_FILE_BYTES) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json, length) != DeserializationError::Ok) return false;
  if (doc[KEY_VERSION].as<uint32_t>() != VERSION) return false;
  const JsonArray array = doc[KEY_MESSAGES].as<JsonArray>();
  if (array.isNull()) return false;
  for (const JsonObject entry : array) {
    const char* role = entry[KEY_ROLE] | "";
    const char* text = entry[KEY_TEXT];
    if (text == nullptr) continue;
    const bool user = strcmp(role, ROLE_USER) == 0;
    if (!user && strcmp(role, ROLE_ASSISTANT) != 0) continue;
    const size_t textLength = strlen(text);
    // An oversized message is dropped, not truncated: half an answer reads as
    // a complete one to the model on the next turn.
    if (textLength == 0 || textLength > MAX_MESSAGE_BYTES) continue;
    messages.push_back(Message{user, std::string(text, textLength)});
  }
  trim(messages);
  return true;
}

}  // namespace aichat
