#include "AiConfiguration.h"

#include <Logging.h>
#include <nvs.h>

#include <cstring>

namespace {
constexpr char NAMESPACE[] = "ai_config";
constexpr char RECORD[] = "config";

bool validProvider(const uint8_t provider) { return provider <= static_cast<uint8_t>(AiProvider::OpenAiCompatible); }

void clear(AiConfiguration& configuration) {
  configuration.formatVersion = AiConfiguration::FORMAT_VERSION;
  configuration.provider = AiProvider::None;
  memset(configuration.endpoint, 0, sizeof(configuration.endpoint));
  memset(configuration.model, 0, sizeof(configuration.model));
  memset(configuration.apiKey, 0, sizeof(configuration.apiKey));
}

bool valid(const AiConfiguration& configuration) {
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
  const esp_err_t result = nvs_get_blob(handle, RECORD, &configuration, &size);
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
  const bool ok =
      nvs_set_blob(handle, RECORD, &configuration, sizeof(configuration)) == ESP_OK && nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  if (!ok) LOG_ERR("AI", "Could not save configuration");
  return ok;
}
