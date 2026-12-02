#include "AiToolCalls.h"

#include <ArduinoJson.h>

#include <cstring>

namespace {
bool copyInto(char* destination, const size_t capacity, const char* source, size_t length) {
  if (length >= capacity) return false;
  memcpy(destination, source, length);
  destination[length] = '\0';
  return true;
}
}  // namespace

void AiToolCalls::reset() {
  callCount = 0;
  for (auto& call : calls) call = Call{};
  for (auto& index : openAiIndexes) index = -1;
  for (auto& block : anthropicBlocks) block = -1;
}

AiToolCalls::Call* AiToolCalls::append() {
  if (callCount == MAX_CALLS) return nullptr;
  Call& call = calls[callCount++];
  call = Call{};
  openAiIndexes[callCount - 1] = -1;
  anthropicBlocks[callCount - 1] = -1;
  return &call;
}

AiToolCalls::Call* AiToolCalls::callForId(const char* id) {
  if (id == nullptr || id[0] == '\0') return nullptr;
  for (size_t i = 0; i < callCount; ++i) {
    if (strcmp(calls[i].id, id) == 0) return &calls[i];
  }
  return nullptr;
}

AiToolCalls::Call* AiToolCalls::openAiCallForIndex(const int16_t index) {
  for (size_t i = 0; i < callCount; ++i) {
    if (openAiIndexes[i] == index) return &calls[i];
  }
  Call* call = append();
  if (call != nullptr) openAiIndexes[callCount - 1] = index;
  return call;
}

AiToolCalls::Call* AiToolCalls::anthropicCallForBlock(const int16_t index) {
  for (size_t i = 0; i < callCount; ++i) {
    if (anthropicBlocks[i] == index) return &calls[i];
  }
  Call* call = append();
  if (call != nullptr) anthropicBlocks[callCount - 1] = index;
  return call;
}

bool AiToolCalls::feed(const Format format, const char* json, const size_t length) {
  if (json == nullptr || length == 0) return true;
  JsonDocument event;
  if (deserializeJson(event, json, length) != DeserializationError::Ok) return false;

  if (format == Format::OpenAi) {
    const JsonArray choices = event["choices"].as<JsonArray>();
    if (choices.isNull() || choices.size() == 0) return true;
    const JsonArray toolCalls = choices[0]["delta"]["tool_calls"].as<JsonArray>();
    if (toolCalls.isNull()) return true;
    for (const JsonObject entry : toolCalls) {
      const auto index = static_cast<int16_t>(entry["index"] | 0);
      Call* call = openAiCallForIndex(index);
      if (call == nullptr) return true;  // over the call cap; ignore the rest
      const char* id = entry["id"] | "";
      if (id[0] != '\0' && !copyInto(call->id, sizeof(call->id), id, strlen(id))) return false;
      const char* name = entry["function"]["name"] | "";
      if (name[0] != '\0' && !copyInto(call->name, sizeof(call->name), name, strlen(name))) return false;
      const char* fragment = entry["function"]["arguments"] | "";
      const size_t fragmentLength = strlen(fragment);
      if (fragmentLength > 0) {
        const size_t room = MAX_ARGUMENT_BYTES - call->argumentBytes;
        const size_t take = fragmentLength < room ? fragmentLength : room;
        memcpy(call->arguments + call->argumentBytes, fragment, take);
        call->argumentBytes += take;
        call->arguments[call->argumentBytes] = '\0';
        if (take < fragmentLength) call->truncated = true;
      }
    }
    return true;
  }

  // Anthropic: the block start carries id and name, the deltas carry the JSON
  // argument fragments, and the block stop ends it.
  const char* type = event["type"] | "";
  if (strcmp(type, "content_block_start") == 0) {
    const JsonObject block = event["content_block"];
    if (block.isNull() || strcmp(block["type"] | "", "tool_use") != 0) return true;
    const auto index = static_cast<int16_t>(event["index"] | 0);
    Call* call = anthropicCallForBlock(index);
    if (call == nullptr) return true;
    const char* id = block["id"] | "";
    const char* name = block["name"] | "";
    if (id[0] != '\0' && !copyInto(call->id, sizeof(call->id), id, strlen(id))) return false;
    if (name[0] != '\0' && !copyInto(call->name, sizeof(call->name), name, strlen(name))) return false;
    return true;
  }
  if (strcmp(type, "content_block_delta") == 0) {
    const JsonObject delta = event["delta"];
    if (delta.isNull() || strcmp(delta["type"] | "", "input_json_delta") != 0) return true;
    const auto index = static_cast<int16_t>(event["index"] | 0);
    const Call* existing = nullptr;
    for (size_t i = 0; i < callCount; ++i) {
      if (anthropicBlocks[i] == index) existing = &calls[i];
    }
    if (existing == nullptr) return true;
    auto* call = const_cast<Call*>(existing);
    const char* fragment = delta["partial_json"] | "";
    const size_t fragmentLength = strlen(fragment);
    if (fragmentLength == 0) return true;
    const size_t room = MAX_ARGUMENT_BYTES - call->argumentBytes;
    const size_t take = fragmentLength < room ? fragmentLength : room;
    memcpy(call->arguments + call->argumentBytes, fragment, take);
    call->argumentBytes += take;
    call->arguments[call->argumentBytes] = '\0';
    if (take < fragmentLength) call->truncated = true;
    return true;
  }
  return true;
}
