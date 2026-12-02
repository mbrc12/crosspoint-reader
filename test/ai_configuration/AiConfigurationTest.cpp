#include <AiConfiguration.h>
#include <gtest/gtest.h>
#include <nvs.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
std::map<std::string, std::vector<uint8_t>> values;
// NVS stages writes and applies them on commit, so a failed commit leaves the
// previously stored record readable.
std::map<std::string, std::vector<uint8_t>> staged;
bool present = false;
bool failCommit = false;
}  // namespace

esp_err_t nvs_open(const char*, int mode, nvs_handle_t* handle) {
  if (!present && mode == NVS_READONLY) return ESP_ERR_NVS_NOT_FOUND;
  present = true;
  *handle = 1;
  return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* out, size_t* length) {
  const auto found = values.find(key);
  if (found == values.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (*length < found->second.size()) return ESP_ERR_NVS_INVALID_LENGTH;
  *length = found->second.size();
  std::memcpy(out, found->second.data(), found->second.size());
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char* key, const void* data, size_t length) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  staged[key] = std::vector<uint8_t>(bytes, bytes + length);
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) {
  if (failCommit) return ESP_ERR_NVS_NOT_FOUND;
  for (auto& [key, value] : staged) values[key] = std::move(value);
  staged.clear();
  return ESP_OK;
}
void nvs_close(nvs_handle_t) {}

class AiConfigurationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    values.clear();
    staged.clear();
    present = false;
    failCommit = false;
  }
};

TEST_F(AiConfigurationTest, MissingStoreIsUnconfigured) {
  AiConfiguration configuration;
  ASSERT_TRUE(AiConfigurationStore::load(configuration));
  EXPECT_EQ(configuration.provider, AiProvider::None);
  EXPECT_STREQ(configuration.apiKey, "");
}

TEST_F(AiConfigurationTest, SavesAndLoadsAsOneRecord) {
  AiConfiguration before;
  before.provider = AiProvider::OpenCode;
  std::strcpy(before.endpoint, "https://opencode.ai/inference/go");
  std::strcpy(before.model, "example");
  std::strcpy(before.apiKey, "not-a-real-key");
  ASSERT_TRUE(AiConfigurationStore::save(before));
  EXPECT_EQ(values.size(), 1u);
  AiConfiguration after;
  ASSERT_TRUE(AiConfigurationStore::load(after));
  EXPECT_EQ(after.provider, before.provider);
  EXPECT_STREQ(after.endpoint, before.endpoint);
  EXPECT_STREQ(after.model, before.model);
  EXPECT_STREQ(after.apiKey, before.apiKey);
}

TEST_F(AiConfigurationTest, RejectsUnterminatedOrHeaderInjectedKey) {
  AiConfiguration configuration;
  std::memset(configuration.apiKey, 'a', sizeof(configuration.apiKey));
  EXPECT_FALSE(AiConfigurationStore::save(configuration));
  EXPECT_TRUE(values.empty());
  std::strcpy(configuration.apiKey, "key\r\nInjected: yes");
  EXPECT_FALSE(AiConfigurationStore::save(configuration));
  EXPECT_TRUE(values.empty());
}

TEST_F(AiConfigurationTest, FailedSaveKeepsPreviousConfiguration) {
  AiConfiguration before;
  before.provider = AiProvider::OpenCode;
  std::strcpy(before.model, "first");
  std::strcpy(before.apiKey, "first-key");
  ASSERT_TRUE(AiConfigurationStore::save(before));
  AiConfiguration replacement = before;
  std::strcpy(replacement.apiKey, "second-key");
  failCommit = true;
  EXPECT_FALSE(AiConfigurationStore::save(replacement));
  failCommit = false;
  AiConfiguration after;
  ASSERT_TRUE(AiConfigurationStore::load(after));
  EXPECT_STREQ(after.apiKey, "first-key");
}

TEST_F(AiConfigurationTest, CorruptRecordFailsClosed) {
  present = true;
  values["config"] = std::vector<uint8_t>{1, 2, 3};
  AiConfiguration configuration;
  EXPECT_FALSE(AiConfigurationStore::load(configuration));
  EXPECT_EQ(configuration.provider, AiProvider::None);
  EXPECT_STREQ(configuration.apiKey, "");
}

TEST_F(AiConfigurationTest, PreservesKeysAcrossProviderChanges) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "opencode-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  ASSERT_TRUE(AiConfigurationStore::selectProvider(config, AiProvider::Anthropic));
  EXPECT_STREQ(config.apiKey, "");
  std::strcpy(config.apiKey, "anthropic-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  EXPECT_STREQ(config.providerKeys[static_cast<size_t>(AiProvider::OpenCode)], "opencode-key");
  EXPECT_STREQ(config.providerKeys[static_cast<size_t>(AiProvider::Anthropic)], "anthropic-key");
  ASSERT_TRUE(AiConfigurationStore::selectProvider(config, AiProvider::OpenCode));
  EXPECT_STREQ(config.apiKey, "opencode-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  EXPECT_STREQ(config.apiKey, "opencode-key");
  EXPECT_STREQ(config.providerKeys[static_cast<size_t>(AiProvider::Anthropic)], "anthropic-key");
}

TEST_F(AiConfigurationTest, MigratesVersionOneKeyWithoutLosingIt) {
  struct Legacy {
    uint32_t version;
    AiProvider provider;
    char endpoint[AiConfiguration::MAX_ENDPOINT_BYTES + 1];
    char model[AiConfiguration::MAX_MODEL_BYTES + 1];
    char apiKey[AiConfiguration::MAX_KEY_BYTES + 1];
  } legacy{};
  legacy.version = 1;
  legacy.provider = AiProvider::Anthropic;
  std::strcpy(legacy.apiKey, "existing-key");
  present = true;
  const auto* bytes = reinterpret_cast<const uint8_t*>(&legacy);
  values["config"] = std::vector<uint8_t>(bytes, bytes + sizeof(legacy));
  AiConfiguration config;
  ASSERT_TRUE(AiConfigurationStore::load(config));
  EXPECT_STREQ(config.apiKey, "existing-key");
  EXPECT_STREQ(config.providerKeys[static_cast<size_t>(AiProvider::Anthropic)], "existing-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  EXPECT_STREQ(config.apiKey, "existing-key");
}

TEST_F(AiConfigurationTest, ClearingOneKeyKeepsOtherProviders) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "opencode-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  ASSERT_TRUE(AiConfigurationStore::selectProvider(config, AiProvider::Anthropic));
  std::strcpy(config.apiKey, "anthropic-key");
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  config.apiKey[0] = '\0';
  ASSERT_TRUE(AiConfigurationStore::save(config));
  ASSERT_TRUE(AiConfigurationStore::load(config));
  EXPECT_STREQ(config.apiKey, "");
  ASSERT_TRUE(AiConfigurationStore::selectProvider(config, AiProvider::OpenCode));
  EXPECT_STREQ(config.apiKey, "opencode-key");
}
