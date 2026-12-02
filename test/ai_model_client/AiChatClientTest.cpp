#include <AiChatClient.h>
#include <AiProtocol.h>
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
  ai::Request request;
  request.system = "Instruction";
  request.messages.push_back(ai::Message{true, "Question"});
  request.sessionId = "test-session";
  fake::body =
      "data: {\"choices\":[{\"delta\":{\"content\":\"Answer\"}}]}\n\n"
      "data: [DONE]\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, AiChatClient::ToolHandler{}, nullptr, nullptr,
                                   status),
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
  ai::Request request;
  request.system = "Instruction";
  request.messages.push_back(ai::Message{true, "Question"});
  fake::body =
      "data: {\"type\":\"message_start\"}\n\n"
      "data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\","
      "\"text\":\"Answer\"}}\n\n"
      "data: {\"type\":\"message_stop\"}\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, AiChatClient::ToolHandler{}, nullptr, nullptr,
                                   status),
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
  ai::Request request;
  request.messages.push_back(ai::Message{true, "Question"});
  request.sessionId = "session";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, AiChatClient::ToolHandler{}, nullptr, nullptr,
                                   status),
            AiChatClient::Result::InvalidRequest);
  EXPECT_TRUE(fake::headers.empty());
  std::strcpy(config.apiKey, "test-key");
  fake::body = "data: {\"choices\":[{\"delta\":{\"content\":\"unfinished\"}}]}\n\n";
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, AiChatClient::ToolHandler{}, nullptr, nullptr,
                                   status),
            AiChatClient::Result::InvalidResponse);
}

TEST_F(AiChatClientTest, AcceptsOpenCodeUsageAfterToolCall) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "glm-5.3-flash");
  ai::Request request;
  request.messages.push_back(ai::Message{true, "List chapters"});
  fake::body =
      "data: "
      "{\"id\":\"chatcmpl-c73\",\"object\":\"chat.completion.chunk\",\"created\":1796194394,\"model\":\"glm-5.3-"
      "flash\",\"choices\":[{\"index\":0,\"finish_reason\":null,\"logprobs\":null,\"delta\":{\"role\":\"assistant\","
      "\"content\":\"I'll start.\"}}]}\n\n"
      "data: "
      "{\"id\":\"chatcmpl-c73\",\"object\":\"chat.completion.chunk\",\"created\":1796194394,\"model\":\"glm-5.3-"
      "flash\",\"choices\":[{\"index\":0,\"finish_reason\":\"tool_calls\",\"logprobs\":null,\"delta\":{\"tool_calls\":["
      "{\"index\":0,\"id\":\"chatcmpl-tool-bb8c5178418ded01\",\"type\":\"function\",\"function\":{\"name\":\"list_"
      "chapters\",\"arguments\":\"{}\"}}]}}]}\n\n"
      "data: "
      "{\"id\":\"chatcmpl-c73\",\"object\":\"chat.completion.chunk\",\"created\":1796194394,\"model\":\"glm-5.3-"
      "flash\",\"choices\":[],\"usage\":{\"prompt_tokens\":146,\"completion_tokens\":7,\"total_tokens\":153,\"prompt_"
      "tokens_details\":{\"cached_tokens\":0},\"completion_tokens_details\":{\"reasoning_tokens\":0},\"cost\":0,"
      "\"opencode\":{\"billing_source\":\"go\",\"list_cost\":0.0000254,\"allowance\":0.0000254,\"tokens\":{\"input\":"
      "146,\"output\":7,\"reasoning\":0,\"cache_read\":0,\"cache_write_5m\":0,\"cache_write_1h\":0}}}}\n\n"
      "data: [DONE]\n\n";
  std::string output;
  int status = 0;
  const auto result = AiChatClient::converse(config, request, appendText, &output, {}, nullptr, nullptr, status);
  EXPECT_EQ(result, AiChatClient::Result::InvalidResponse);  // Tools were not enabled.
  EXPECT_EQ(status, 200);
  EXPECT_EQ(output, "I'll start.");
}

TEST_F(AiChatClientTest, CompletesOpenCodeToolRoundAfterIntroText) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "glm-5.3-flash");
  ai::Request request;
  request.messages.push_back(ai::Message{true, "Summarize"});
  fake::responses = {
      "data: {\"choices\":[{\"delta\":{\"content\":\"I'll start.\"}}]}\n\n"
      "data: "
      "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"function\":{\"name\":\"list_"
      "chapters\",\"arguments\":\"{}\"}}]}}]}\n\n"
      "data: [DONE]\n\n",
      "data: {\"choices\":[{\"delta\":{\"content\":\"The story begins.\"}}]}\n\n"
      "data: [DONE]\n\n"};
  AiChatClient::ToolHandler handler;
  handler.run = [](void*, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) {
    if (calls.count() != 1) return false;
    results.push_back(ai::ToolResult{calls.call(0).id, calls.call(0).name, "{\"chapters\":[]}", false});
    return true;
  };
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, handler, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_EQ(output, "I'll start.The story begins.");
  ASSERT_EQ(fake::requests.size(), 2u);
  JsonDocument sent;
  ASSERT_FALSE(deserializeJson(sent, fake::requests[1]));
  EXPECT_STREQ(sent["messages"][1]["tool_calls"][0]["function"]["name"], "list_chapters");
  EXPECT_STREQ(sent["messages"][2]["tool_call_id"], "call_1");
}

TEST_F(AiChatClientTest, ReportsMemoryLimitWithoutDroppingToolResults) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  ai::Request request;
  request.messages.push_back(ai::Message{true, "Read the book"});
  const std::string toolResponse =
      "data: "
      "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"function\":{\"name\":\"read_ranges\","
      "\"arguments\":\"{}\"}}]}}]}\n\n"
      "data: [DONE]\n\n";
  fake::responses.assign(16, toolResponse);
  fake::responses.push_back(
      "data: {\"choices\":[{\"delta\":{\"content\":\"Done\"}}]}\n\n"
      "data: [DONE]\n\n");
  AiChatClient::ToolHandler handler;
  handler.run = [](void*, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) {
    results.push_back(ai::ToolResult{calls.call(0).id, calls.call(0).name, std::string(8000, 'x'), false});
    return true;
  };
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, handler, nullptr, nullptr, status),
            AiChatClient::Result::OutOfMemory);
  EXPECT_TRUE(output.empty());
  ASSERT_GT(fake::requests.size(), 1u);
  for (const auto& body : fake::requests) {
    EXPECT_LE(body.size(), 24576u);
    EXPECT_EQ(body.find("older_tool_result_omitted_to_fit_context"), std::string::npos);
  }
}

TEST_F(AiChatClientTest, RetriesTransientHttpFailuresUpToThreeAttempts) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  ai::Request request;
  request.messages.push_back({true, "Question"});
  fake::statuses = {503, 429, 200};
  fake::body = "data: {\"choices\":[{\"delta\":{\"content\":\"Answer\"}}]}\n\ndata: [DONE]\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, {}, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_EQ(fake::requests.size(), 3u);
  EXPECT_EQ(output, "Answer");
}

TEST_F(AiChatClientTest, DoesNotRetryAfterPartialVisibleAnswer) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  ai::Request request;
  request.messages.push_back({true, "Question"});
  fake::body = "data: {\"choices\":[{\"delta\":{\"content\":\"Partial\"}}]}\n\n";
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, {}, nullptr, nullptr, status),
            AiChatClient::Result::InvalidResponse);
  EXPECT_EQ(fake::requests.size(), 1u);
  EXPECT_EQ(output, "Partial");
}

TEST_F(AiChatClientTest, SupportsSixtyFourToolRounds) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  ai::Request request;
  request.messages.push_back({true, "Read"});
  const std::string toolResponse =
      "data: "
      "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c\",\"function\":{\"name\":\"list_chapters\","
      "\"arguments\":\"{}\"}}]}}]}\n\n"
      "data: [DONE]\n\n";
  fake::responses.assign(64, toolResponse);
  fake::responses.push_back("data: {\"choices\":[{\"delta\":{\"content\":\"Done\"}}]}\n\ndata: [DONE]\n\n");
  AiChatClient::ToolHandler handler;
  handler.run = [](void*, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) {
    results.push_back({calls.call(0).id, calls.call(0).name, "{}", false});
    return true;
  };
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, handler, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_EQ(fake::requests.size(), 65u);
  EXPECT_EQ(output, "Done");
}

TEST_F(AiChatClientTest, KeepsTheTurnBoundedAndMarksOmittedResults) {
  AiConfiguration config;
  config.provider = AiProvider::OpenCode;
  std::strcpy(config.apiKey, "test-key");
  std::strcpy(config.model, "test-model");
  ai::Request request;
  request.messages.push_back({true, "Read widely"});
  const std::string toolResponse =
      "data: "
      "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"function\":{\"name\":\"read_ranges\","
      "\"arguments\":\"{}\"}}]}}]}\n\n"
      "data: [DONE]\n\n";
  fake::responses.assign(12, toolResponse);
  fake::responses.push_back("data: {\"choices\":[{\"delta\":{\"content\":\"Done\"}}]}\n\ndata: [DONE]\n\n");
  AiChatClient::ToolHandler handler;
  handler.run = [](void*, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) {
    // 60 KB per round: the turn must shed older evidence instead of failing.
    results.push_back({calls.call(0).id, calls.call(0).name, std::string(60000, 'x'), false});
    return true;
  };
  std::string output;
  int status = 0;
  EXPECT_EQ(AiChatClient::converse(config, request, appendText, &output, handler, nullptr, nullptr, status),
            AiChatClient::Result::Ok);
  EXPECT_EQ(output, "Done");
  // Every request stays inside the internal body cap the fake transport sees.
  for (const auto& body : fake::requests) EXPECT_LE(body.size(), 24576u);
  EXPECT_NE(fake::requests.back().find("earlier tool result removed"), std::string::npos);
}
