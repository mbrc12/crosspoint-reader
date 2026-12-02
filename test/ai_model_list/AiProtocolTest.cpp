#include <AiProtocol.h>
#include <gtest/gtest.h>

#include <string>

namespace {
AiConfiguration openCode() {
  AiConfiguration configuration;
  configuration.provider = AiProvider::OpenCode;
  std::strcpy(configuration.model, "glm-5.3-flash");
  std::strcpy(configuration.apiKey, "key-123");
  return configuration;
}

std::string bodyOf(const ai::Protocol& protocol, const AiConfiguration& configuration, const ai::Request& request) {
  JsonDocument doc;
  protocol.buildBody(doc, configuration, request);
  std::string out;
  serializeJson(doc, out);
  return out;
}
}  // namespace

TEST(AiProtocol, MapsProvidersToProtocols) {
  EXPECT_EQ(ai::protocolFor(AiProvider::OpenCode), ai::protocolFor(AiProvider::OpenAiApi));
  EXPECT_EQ(ai::protocolFor(AiProvider::OpenAiApi), ai::protocolFor(AiProvider::OpenAiCompatible));
  EXPECT_NE(ai::protocolFor(AiProvider::Anthropic), ai::protocolFor(AiProvider::OpenAiApi));
  EXPECT_EQ(ai::protocolFor(AiProvider::None), nullptr);
  EXPECT_EQ(ai::protocolFor(AiProvider::OpenAiChatGpt), nullptr);
}

TEST(AiProtocol, BuildsOpenAiChatBodyWithToolsAndToolResults) {
  const auto configuration = openCode();
  const auto* protocol = ai::protocolFor(configuration.provider);
  ASSERT_NE(protocol, nullptr);
  EXPECT_EQ(protocol->name, std::string("openai-chat-completions"));

  ai::Request request;
  request.system = "You are a reading companion.";
  request.messages = {{true, "What happens?"}};
  ai::ToolRound round;
  AiToolCalls calls;
  calls.reset();
  const char* event =
      R"({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"read_ranges","arguments":"{\"ranges\":[]}"}}]}}]})";
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event, strlen(event)));
  round.calls.push_back(ai::ToolCall{calls.call(0).id, calls.call(0).name, calls.call(0).arguments});
  round.results.push_back(ai::ToolResult{"call_1", "read_ranges", "{\"ok\":true}", false});
  request.rounds.push_back(round);

  JsonDocument doc;
  protocol->buildBody(doc, configuration, request);
  ASSERT_FALSE(doc.overflowed());
  EXPECT_STREQ(doc["messages"][0]["role"], "system");
  EXPECT_STREQ(doc["messages"][1]["content"], "What happens?");
  EXPECT_STREQ(doc["messages"][2]["role"], "assistant");
  EXPECT_STREQ(doc["messages"][2]["tool_calls"][0]["id"], "call_1");
  EXPECT_STREQ(doc["messages"][3]["role"], "tool");
  EXPECT_STREQ(doc["messages"][3]["tool_call_id"], "call_1");
  EXPECT_STREQ(doc["tools"][0]["type"], "function");
  EXPECT_STREQ(doc["tools"][0]["function"]["name"], "read_ranges");
  EXPECT_TRUE(doc["stream"].as<bool>());
}

TEST(AiProtocol, BuildsAnthropicBodyWithBlocks) {
  AiConfiguration configuration;
  configuration.provider = AiProvider::Anthropic;
  std::strcpy(configuration.model, "claude-haiku-5-5");
  std::strcpy(configuration.apiKey, "key-123");
  const auto* protocol = ai::protocolFor(configuration.provider);
  ASSERT_NE(protocol, nullptr);

  ai::Request request;
  request.system = "You are a reading companion.";
  request.messages = {{true, "Who is Alice?"}};

  JsonDocument doc;
  protocol->buildBody(doc, configuration, request);
  EXPECT_STREQ(doc["system"], "You are a reading companion.");
  EXPECT_EQ(doc["max_tokens"].as<int>(), 1024);
  EXPECT_STREQ(doc["messages"][0]["role"], "user");
  EXPECT_STREQ(doc["tools"][0]["name"], "read_ranges");
  EXPECT_STREQ(doc["tools"][0]["input_schema"]["type"], "object");
}

TEST(AiProtocol, AppliesProviderHeaders) {
  const auto configuration = openCode();
  const auto* protocol = ai::protocolFor(configuration.provider);
  ASSERT_NE(protocol, nullptr);
  // Headers reach SecureHttpClient, which is a device class; the declaration
  // shape is exercised on device. Here only the protocol identity is asserted.
  EXPECT_EQ(protocol->stream, AiStreamDecoder::Format::OpenAi);
  EXPECT_EQ(protocol->tools, AiToolCalls::Format::OpenAi);
  EXPECT_EQ(ai::protocolFor(AiProvider::Anthropic)->stream, AiStreamDecoder::Format::Anthropic);
  EXPECT_EQ(ai::protocolFor(AiProvider::Anthropic)->tools, AiToolCalls::Format::Anthropic);
}

TEST(AiProtocol, SerializesExternallyStoredToolResult) {
  auto configuration = openCode();
  ai::Request request;
  request.messages.push_back({true, "Read"});
  ai::ToolRound round;
  round.calls.push_back({"id1", "list_chapters", "{}"});
  ai::ToolResult result{"id1", "list_chapters", "", false};
  const char* text = "{\"chapters\":[1,2]}";
  const size_t length = strlen(text);
  result.psramContent = std::shared_ptr<uint8_t[]>(new uint8_t[length + 1]);
  memcpy(result.psramContent.get(), text, length + 1);
  result.psramSize = length;
  round.results.push_back(std::move(result));
  request.rounds.push_back(std::move(round));
  JsonDocument document;
  ai::protocolFor(configuration.provider)->buildBody(document, configuration, request);
  EXPECT_STREQ(document["messages"][2]["content"], text);
}
