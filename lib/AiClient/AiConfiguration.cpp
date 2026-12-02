#include <AiConfiguration.h>
#include <Logging.h>
#include <nvs.h>

#include <cstring>

namespace {
constexpr char NAMESPACE[] = "ai_config";
constexpr char RECORD[] = "config";

struct LegacyConfiguration {
  uint32_t formatVersion;
  AiProvider provider;
  char endpoint[AiConfiguration::MAX_ENDPOINT_BYTES + 1];
  char model[AiConfiguration::MAX_MODEL_BYTES + 1];
  char apiKey[AiConfiguration::MAX_KEY_BYTES + 1];
};

bool validProvider(const uint8_t provider) { return provider <= static_cast<uint8_t>(AiProvider::OpenAiCompatible); }

void clear(AiConfiguration& configuration) {
  configuration.formatVersion = AiConfiguration::FORMAT_VERSION;
  configuration.provider = AiProvider::None;
  memset(configuration.endpoint, 0, sizeof(configuration.endpoint));
  memset(configuration.model, 0, sizeof(configuration.model));
  memset(configuration.apiKey, 0, sizeof(configuration.apiKey));
  memset(configuration.providerKeys, 0, sizeof(configuration.providerKeys));
}

bool valid(const AiConfiguration& configuration) {
  for (const auto& key : configuration.providerKeys) {
    if (strnlen(key, sizeof(key)) == sizeof(key) || strpbrk(key, "\r\n")) return false;
  }
  return configuration.formatVersion == AiConfiguration::FORMAT_VERSION &&
         validProvider(static_cast<uint8_t>(configuration.provider)) &&
         strnlen(configuration.endpoint, sizeof(configuration.endpoint)) < sizeof(configuration.endpoint) &&
         strnlen(configuration.model, sizeof(configuration.model)) < sizeof(configuration.model) &&
         strnlen(configuration.apiKey, sizeof(configuration.apiKey)) < sizeof(configuration.apiKey) &&
         !strpbrk(configuration.endpoint, "\r\n") && !strpbrk(configuration.apiKey, "\r\n");
}
}  // namespace

bool AiConfigurationStore::load(AiConfiguration& configuration) {
  clear(configuration);
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(NAMESPACE, NVS_READONLY, &handle);
  if (opened == ESP_ERR_NVS_NOT_FOUND) return true;
  if (opened != ESP_OK) {
    LOG_ERR("AI", "Could not open configuration: %d", static_cast<int>(opened));
    return false;
  }
  size_t size = sizeof(configuration);
  esp_err_t result = nvs_get_blob(handle, RECORD, &configuration, &size);
  if (result == ESP_OK && size == sizeof(LegacyConfiguration) && configuration.formatVersion == 1) {
    configuration.formatVersion = AiConfiguration::FORMAT_VERSION;
    memset(configuration.providerKeys, 0, sizeof(configuration.providerKeys));
    if (validProvider(static_cast<uint8_t>(configuration.provider)) &&
        strnlen(configuration.apiKey, sizeof(configuration.apiKey)) < sizeof(configuration.apiKey)) {
      memcpy(configuration.providerKeys[static_cast<size_t>(configuration.provider)], configuration.apiKey,
             sizeof(configuration.apiKey));
    }
    size = sizeof(configuration);
  }
  nvs_close(handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    clear(configuration);
    return true;
  }
  if (result != ESP_OK || size != sizeof(configuration) || !valid(configuration)) {
    clear(configuration);
    LOG_ERR("AI", "Could not read configuration");
    return false;
  }
  return true;
}

bool AiConfigurationStore::selectProvider(AiConfiguration& configuration, const AiProvider provider) {
  if (!validProvider(static_cast<uint8_t>(provider))) return false;
  if (provider != configuration.provider) {
    memcpy(configuration.apiKey, configuration.providerKeys[static_cast<size_t>(provider)],
           sizeof(configuration.apiKey));
    configuration.model[0] = '\0';
    configuration.provider = provider;
  }
  return true;
}

bool AiConfigurationStore::save(const AiConfiguration& configuration) {
  if (!valid(configuration)) {
    LOG_ERR("AI", "Invalid configuration");
    return false;
  }
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(NAMESPACE, NVS_READWRITE, &handle);
  if (opened != ESP_OK) {
    LOG_ERR("AI", "Could not open configuration: %d", static_cast<int>(opened));
    return false;
  }
  AiConfiguration stored = configuration;
  memcpy(stored.providerKeys[static_cast<size_t>(stored.provider)], stored.apiKey, sizeof(stored.apiKey));
  const bool ok = nvs_set_blob(handle, RECORD, &stored, sizeof(stored)) == ESP_OK && nvs_commit(handle) == ESP_OK;
  memset(stored.apiKey, 0, sizeof(stored.apiKey));
  memset(stored.providerKeys, 0, sizeof(stored.providerKeys));
  nvs_close(handle);
  if (!ok) LOG_ERR("AI", "Could not save configuration");
  return ok;
}
