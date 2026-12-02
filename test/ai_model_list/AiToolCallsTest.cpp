#include <AiToolCalls.h>
#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <string>

namespace {
// Events are built with ArduinoJson so the escaping of embedded argument JSON
// cannot make a fixture invalid by accident.
std::string openAiEvent(const int index, const char* id, const char* name, const char* argumentFragment) {
  JsonDocument doc;
  JsonArray choices = doc["choices"].to<JsonArray>();
  JsonArray toolCalls = choices.add<JsonObject>()["delta"]["tool_calls"].to<JsonArray>();
  JsonObject call = toolCalls.add<JsonObject>();
  call["index"] = index;
  if (id) call["id"] = id;
  if (name) call["function"]["name"] = name;
  if (argumentFragment) call["function"]["arguments"] = argumentFragment;
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string openAiTextEvent(const char* content) {
  JsonDocument doc;
  JsonArray choices = doc["choices"].to<JsonArray>();
  choices.add<JsonObject>()["delta"]["content"] = content;
  std::string out;
  serializeJson(doc, out);
  return out;
}
}  // namespace

namespace {
const AiToolCalls::Format kOpenAi = AiToolCalls::Format::OpenAi;
const AiToolCalls::Format kAnthropic = AiToolCalls::Format::Anthropic;
}  // namespace

TEST(AiToolCalls, AssemblesOpenAiFragments) {
  AiToolCalls calls;
  calls.reset();
  const std::string first = openAiEvent(0, "call_1", "read_ranges", R"({"ranges":[{"chap)");
  const std::string second = openAiEvent(0, nullptr, nullptr, R"(ter":5,"start":0,"end":40}]})");
  ASSERT_TRUE(calls.feed(kOpenAi, first.data(), first.size()));
  ASSERT_TRUE(calls.feed(kOpenAi, second.data(), second.size()));
  ASSERT_EQ(calls.count(), 1u);
  EXPECT_EQ(std::string(calls.call(0).id), "call_1");
  EXPECT_EQ(std::string(calls.call(0).name), "read_ranges");
  EXPECT_EQ(std::string(calls.call(0).arguments), R"({"ranges":[{"chapter":5,"start":0,"end":40}]})");
  EXPECT_FALSE(calls.call(0).truncated);
}

TEST(AiToolCalls, KeepsParallelOpenAiCallsApart) {
  AiToolCalls calls;
  calls.reset();
  const char* first =
      R"({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"a","function":{"name":"read_ranges","arguments":"{\"ranges\":[]}"}},{"index":1,"id":"b","function":{"name":"list_chapters","arguments":"{}"}}]}}]})";
  ASSERT_TRUE(calls.feed(kOpenAi, first, strlen(first)));
  ASSERT_EQ(calls.count(), 2u);
  EXPECT_EQ(std::string(calls.call(0).name), "read_ranges");
  EXPECT_EQ(std::string(calls.call(1).name), "list_chapters");
  EXPECT_EQ(std::string(calls.call(1).arguments), "{}");
}

TEST(AiToolCalls, AssemblesAnthropicToolUse) {
  AiToolCalls calls;
  calls.reset();
  const char* start =
      R"({"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_1","name":"read_ranges","input":{}}})";
  const char* delta =
      R"({"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"{\"ranges\":[{\"chapter\":2,\"start\":10,\"end\":20}]}"}})";
  ASSERT_TRUE(calls.feed(kAnthropic, start, strlen(start)));
  ASSERT_TRUE(calls.feed(kAnthropic, delta, strlen(delta)));
  ASSERT_EQ(calls.count(), 1u);
  EXPECT_EQ(std::string(calls.call(0).id), "toolu_1");
  EXPECT_EQ(std::string(calls.call(0).arguments), R"({"ranges":[{"chapter":2,"start":10,"end":20}]})");
}

TEST(AiToolCalls, IgnoresTextEventsAndCapsArguments) {
  AiToolCalls calls;
  calls.reset();
  const std::string text = openAiTextEvent("hello");
  ASSERT_TRUE(calls.feed(kOpenAi, text.data(), text.size()));
  EXPECT_EQ(calls.count(), 0u);

  const std::string big(2000, 'x');
  const std::string event = openAiEvent(0, nullptr, "read_ranges", big.c_str());
  ASSERT_TRUE(calls.feed(kOpenAi, event.data(), event.size()));
  ASSERT_EQ(calls.count(), 1u);
  EXPECT_TRUE(calls.call(0).truncated);
  EXPECT_EQ(calls.call(0).argumentBytes, AiToolCalls::MAX_ARGUMENT_BYTES);
}

TEST(AiToolCalls, RejectsMalformedEventJson) {
  AiToolCalls calls;
  calls.reset();
  EXPECT_FALSE(calls.feed(kOpenAi, "{not json", 9));
}

TEST(AiToolCalls, AcceptsSixteenCallsInOneRound) {
  AiToolCalls calls;
  calls.reset();
  for (int i = 0; i < 16; ++i) {
    char event[256];
    snprintf(
        event, sizeof(event),
        R"({"choices":[{"delta":{"tool_calls":[{"index":%d,"id":"c%d","function":{"name":"list_chapters","arguments":"{}"}}]}}]})",
        i, i);
    ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event, strlen(event)));
  }
  EXPECT_EQ(calls.count(), 16u);
  EXPECT_STREQ(calls.call(15).id, "c15");
}
