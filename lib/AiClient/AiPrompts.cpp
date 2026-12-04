#include "AiPrompts.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Utf8.h>

#include <cstring>
#include <string>

namespace ai {
namespace prompt {
namespace {
// One buffer per prompt, bounded so an oversized file cannot exhaust the heap.
constexpr size_t MAX_PROMPT_BYTES = 2048;

char systemBuffer[MAX_PROMPT_BYTES] = {};
char recapBuffer[MAX_PROMPT_BYTES] = {};
char charactersBuffer[MAX_PROMPT_BYTES] = {};
std::string briefRecapBuffer;
std::string themeBuffer;
bool loaded = false;

void copyInto(char* destination, const char* value) {
  if (value == nullptr || value[0] == '\0') return;
  strncpy(destination, value, MAX_PROMPT_BYTES - 1);
  destination[MAX_PROMPT_BYTES - 1] = '\0';
}

void copyInto(std::string& destination, const char* value) {
  if (value == nullptr || value[0] == '\0') return;
  destination.assign(value, strnlen(value, MAX_PROMPT_BYTES - 1));
}

void apply(JsonDocument& document) {
  copyInto(systemBuffer, document["system"] | "");
  copyInto(recapBuffer, document["recap"] | "");
  copyInto(briefRecapBuffer, document["brief_recap"] | "");
  copyInto(charactersBuffer, document["characters"] | "");
  copyInto(themeBuffer, document["theme"] | "");
}
}  // namespace

bool loadOverrides() {
  loaded = true;
  systemBuffer[0] = '\0';
  recapBuffer[0] = '\0';
  charactersBuffer[0] = '\0';
  std::string().swap(briefRecapBuffer);
  std::string().swap(themeBuffer);

  HalFile file;
  if (!Storage.openFileForRead("AI", OVERRIDE_PATH, file)) return false;
  const size_t size = file.size();
  if (size == 0 || size > MAX_PROMPT_BYTES * 6) {
    file.close();
    return false;
  }
  std::string text;
  text.resize(size);
  const int read = file.read(text.data(), static_cast<int>(size));
  file.close();
  if (read <= 0) return false;
  text.resize(static_cast<size_t>(read));

  JsonDocument document;
  if (deserializeJson(document, text) != DeserializationError::Ok) {
    LOG_ERR("AI", "Cannot parse %s", OVERRIDE_PATH);
    return false;
  }
  apply(document);
  LOG_INF("AI", "Loaded prompt overrides from %s", OVERRIDE_PATH);
  return true;
}

const char* systemPrompt() { return systemBuffer[0] != '\0' ? systemBuffer : SYSTEM; }
const char* recapPrompt() { return recapBuffer[0] != '\0' ? recapBuffer : RECAP; }
const char* briefRecapPrompt() { return briefRecapBuffer.empty() ? BRIEF_RECAP : briefRecapBuffer.c_str(); }
const char* charactersPrompt() { return charactersBuffer[0] != '\0' ? charactersBuffer : CHARACTERS; }
std::string explainMessage(const std::string& passage, const size_t previewChars) {
  // Cut on a codepoint boundary so the italics never carry half a character.
  const auto* cursor = reinterpret_cast<const unsigned char*>(passage.c_str());
  const auto* end = cursor;
  for (size_t i = 0; i < previewChars && *end != '\0'; ++i) utf8NextCodepoint(&end);
  std::string message = "*";
  message.append(passage.data(), static_cast<size_t>(end - cursor));
  message += "\xE2\x80\xA6*\n\n";  // an ellipsis inside the italics
  message += EXPLAIN_INSTRUCTION;
  return message;
}

const char* themePrompt() { return themeBuffer.empty() ? THEME : themeBuffer.c_str(); }

}  // namespace prompt
}  // namespace ai
