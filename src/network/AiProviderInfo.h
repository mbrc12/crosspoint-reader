#pragma once

#include <AiConfiguration.h>

#include <cstddef>
#include <cstdint>

// Providers offered in the on-device model picker. A provider with no stored
// credential cannot list models; selecting it sends the user to the web UI.
struct AiProviderEntry {
  AiProvider provider;
  const char* name;      // Brand name; not translated.
  const char* endpoint;  // Default endpoint shown in the web UI, empty for the custom one.
};

constexpr AiProviderEntry AI_PROVIDERS[] = {
    {AiProvider::OpenCode, "OpenCode Go", "https://opencode.ai/inference/go"},
    {AiProvider::OpenAiApi, "OpenAI", "https://api.openai.com/v1"},
    {AiProvider::Anthropic, "Anthropic", "https://api.anthropic.com"},
    {AiProvider::OpenAiCompatible, "OpenAI-compatible", ""},
};
constexpr size_t AI_PROVIDER_COUNT = sizeof(AI_PROVIDERS) / sizeof(AI_PROVIDERS[0]);

inline const char* aiProviderName(const AiProvider provider) {
  for (const auto& entry : AI_PROVIDERS) {
    if (entry.provider == provider) return entry.name;
  }
  return "";
}

// True when the stored credential is usable for this provider. The custom
// endpoint may legitimately run without a key.
inline bool aiProviderConfigured(const AiConfiguration& configuration, const AiProvider provider) {
  switch (provider) {
    case AiProvider::None:
    case AiProvider::OpenAiChatGpt:
      return false;
    case AiProvider::OpenAiCompatible:
      return configuration.provider == provider && configuration.endpoint[0] != '\0';
    case AiProvider::OpenCode:
    case AiProvider::OpenAiApi:
    case AiProvider::Anthropic:
      return configuration.provider == provider && configuration.apiKey[0] != '\0';
  }
  return false;
}
