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
  static constexpr uint32_t FORMAT_VERSION = 2;
  static constexpr size_t PROVIDER_COUNT = 6;

  uint32_t formatVersion = FORMAT_VERSION;
  AiProvider provider = AiProvider::None;
  char endpoint[MAX_ENDPOINT_BYTES + 1] = {};
  char model[MAX_MODEL_BYTES + 1] = {};
  char apiKey[MAX_KEY_BYTES + 1] = {};
  // Stored separately for each provider; apiKey is the active provider's key.
  char providerKeys[PROVIDER_COUNT][MAX_KEY_BYTES + 1] = {};
};

class AiConfigurationStore {
 public:
  // An absent namespace is an unconfigured device, not an error.
  static bool load(AiConfiguration& configuration);
  static bool save(const AiConfiguration& configuration);
  // Select a provider and restore its saved key. Clears the model on a change.
  static bool selectProvider(AiConfiguration& configuration, AiProvider provider);
};
