#pragma once

#include <cstddef>
#include <cstdint>

enum class AiProvider : uint8_t {
  None = 0,
  OpenCode = 1,
  OpenAiApi = 2,
  OpenAiChatGpt = 3,
  Anthropic = 4,
  OpenAiCompatible = 5,
};

// Allocate with checked ownership in the calling activity or web handler.
struct AiConfiguration {
  static constexpr size_t MAX_ENDPOINT_BYTES = 256;
  static constexpr size_t MAX_MODEL_BYTES = 128;
  static constexpr size_t MAX_KEY_BYTES = 256;
  static constexpr uint32_t FORMAT_VERSION = 1;

  uint32_t formatVersion = FORMAT_VERSION;
  AiProvider provider = AiProvider::None;
  char endpoint[MAX_ENDPOINT_BYTES + 1] = {};
  char model[MAX_MODEL_BYTES + 1] = {};
  char apiKey[MAX_KEY_BYTES + 1] = {};
};

class AiConfigurationStore {
 public:
  // An absent namespace is an unconfigured device, not an error.
  static bool load(AiConfiguration& configuration);
  static bool save(const AiConfiguration& configuration);
};
