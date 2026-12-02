#include <AiModelClient.h>
#include <gtest/gtest.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "SecureHttpClient.h"

extern const char aiTrustedRoots[] = "test root";
namespace fake {
std::string url;
std::map<std::string, std::string> headers;
std::string body;
std::string requestBody;
std::vector<std::string> responses;
std::vector<std::string> requests;
std::vector<int> statuses;
int status;
bool verified;
bool connected;
bool complete;
void reset() {
  url.clear();
  headers.clear();
  requestBody.clear();
  responses.clear();
  requests.clear();
  statuses.clear();
  body = R"({"data":[{"id":"model-a"}]})";
  status = 200;
  verified = false;
  connected = true;
  complete = true;
}
}  // namespace fake
namespace {
bool collect(void* context, const char* id, const char*) {
  static_cast<std::vector<std::string>*>(context)->emplace_back(id);
  return true;
}
bool cancel(void*) { return true; }
}  // namespace

class AiModelClientTest : public ::testing::Test {
 protected:
  void SetUp() override { fake::reset(); }
};

TEST_F(AiModelClientTest, OpenCodeUsesVerifiedHttpsAndBearerKey) {
  AiConfiguration configuration;
  configuration.provider = AiProvider::OpenCode;
  std::strcpy(configuration.apiKey, "test-key");
  std::vector<std::string> models;
  int status = 0;
  EXPECT_EQ(AiModelClient::list(configuration, collect, &models, nullptr, nullptr, status), AiModelClient::Result::Ok);
  EXPECT_TRUE(fake::verified);
  EXPECT_EQ(fake::url, "https://opencode.ai/inference/go/v1/models");
  EXPECT_EQ(fake::headers["Authorization"], "Bearer test-key");
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0], "model-a");
}

TEST_F(AiModelClientTest, RejectsInsecureCustomEndpointBeforeSendingKey) {
  AiConfiguration configuration;
  configuration.provider = AiProvider::OpenAiCompatible;
  std::strcpy(configuration.endpoint, "http://example.test/v1");
  std::strcpy(configuration.apiKey, "test-key");
  int status = 0;
  EXPECT_EQ(AiModelClient::list(configuration, nullptr, nullptr, nullptr, nullptr, status),
            AiModelClient::Result::InvalidEndpoint);
  EXPECT_TRUE(fake::headers.empty());
}

TEST_F(AiModelClientTest, RejectsTruncatedModelResponse) {
  AiConfiguration configuration;
  configuration.provider = AiProvider::OpenCode;
  std::strcpy(configuration.apiKey, "test-key");
  fake::body = R"({"data":[{"id":"model-a"}])";
  int status = 0;
  EXPECT_EQ(AiModelClient::list(configuration, nullptr, nullptr, nullptr, nullptr, status),
            AiModelClient::Result::InvalidResponse);
}

TEST_F(AiModelClientTest, CancellationIsDistinctFromNetworkFailure) {
  AiConfiguration configuration;
  configuration.provider = AiProvider::OpenCode;
  std::strcpy(configuration.apiKey, "test-key");
  int status = 0;
  EXPECT_EQ(AiModelClient::list(configuration, nullptr, nullptr, cancel, nullptr, status),
            AiModelClient::Result::Cancelled);
}
