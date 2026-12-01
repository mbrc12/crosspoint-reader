#include <AiChatClient.h>
#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "SecureHttpClient.h"

namespace {
bool appendText(void* context, const char* value, size_t length) {
  static_cast<std::string*>(context)->append(value, length);
  return true;
}
}  // namespace

class AiChatClientTest : public ::testing::Test {
 protected:
  void SetUp() override { fake::reset(); }
};

TEST_F(AiChatClientTest, StreamsOpenCodeWithVerifiedTls) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  const AiChatClient::Message message{AiChatClient::Role::User, "Question"};
  const AiChatClient::Request request{"Instruction", &message, 1, "test-session"};
  fake::body =
      "data: {\"choices\":[{\"delta\":{\"content\":\"Answer\"}}]}\n\n"
      "data: [DONE]\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::stream(config, request, appendText, &output, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_TRUE(fake::verified);
  EXPECT_EQ(fake::url, "https://opencode.ai/inference/go/openai/v1/chat/completions");
  EXPECT_EQ(fake::headers["Authorization"], "Bearer test-key");
  EXPECT_EQ(fake::headers["x-opencode-session"], "test-session");
  EXPECT_EQ(output, "Answer");
  JsonDocument body;
  ASSERT_FALSE(deserializeJson(body, fake::requestBody));
  EXPECT_STREQ(body["messages"][0]["role"], "system");
  EXPECT_STREQ(body["messages"][1]["content"], "Question");
  EXPECT_TRUE(body["stream"].as<bool>());
}

TEST_F(AiChatClientTest, UsesAnthropicSystemAndHeaders) {
  AiConfiguration config;
  config.provider = AiProvider::Anthropic;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  const AiChatClient::Message message{AiChatClient::Role::User, "Question"};
  const AiChatClient::Request request{"Instruction", &message, 1, nullptr};
  fake::body =
      "data: {\"type\":\"message_start\"}\n\n"
      "data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\","
      "\"text\":\"Answer\"}}\n\n"
      "data: {\"type\":\"message_stop\"}\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::stream(config, request, appendText, &output, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_EQ(fake::headers["x-api-key"], "test-key");
  EXPECT_EQ(fake::headers["anthropic-version"], "2023-06-01");
  JsonDocument body;
  ASSERT_FALSE(deserializeJson(body, fake::requestBody));
  EXPECT_STREQ(body["system"], "Instruction");
  EXPECT_EQ(body["max_tokens"].as<int>(), 1024);
}

TEST_F(AiChatClientTest, RejectsHeaderInjectionAndTruncatedStream) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key\r\nInjected: yes");
  std::strcpy(config.model, "test-model");
  const AiChatClient::Message message{AiChatClient::Role::User, "Question"};
  const AiChatClient::Request request{nullptr, &message, 1, "session"};
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::stream(config, request, appendText, &output, nullptr, nullptr, status),
            AiChatClient::Result::InvalidRequest);
  EXPECT_TRUE(fake::headers.empty());
  std::strcpy(config.apiKey, "test-key");
  fake::body = "data: {\"choices\":[{\"delta\":{\"content\":\"unfinished\"}}]}\n\n";
  EXPECT_EQ(AiChatClient::stream(config, request, appendText, &output, nullptr, nullptr, status),
            AiChatClient::Result::InvalidResponse);
}
