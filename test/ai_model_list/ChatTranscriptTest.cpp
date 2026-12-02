#include <ChatTranscript.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {
std::vector<aichat::Message> roundTrip(const std::vector<aichat::Message>& messages) {
  const std::string json = aichat::serialize(messages);
  std::vector<aichat::Message> parsed;
  EXPECT_FALSE(json.empty());
  EXPECT_TRUE(aichat::parse(json.data(), json.size(), parsed));
  return parsed;
}
}  // namespace

TEST(ChatTranscript, RoundTripsRolesAndText) {
  const std::vector<aichat::Message> messages = {{true, "Summarize this chapter"}, {false, "It is a beginning."}};
  const auto parsed = roundTrip(messages);
  ASSERT_EQ(parsed.size(), 2u);
  EXPECT_TRUE(parsed[0].fromUser);
  EXPECT_EQ(parsed[0].text, "Summarize this chapter");
  EXPECT_FALSE(parsed[1].fromUser);
  EXPECT_EQ(parsed[1].text, "It is a beginning.");
}

TEST(ChatTranscript, KeepsUnicodeAndNewlines) {
  const std::vector<aichat::Message> messages = {
      {true, "Qui est Alice ?"},
      {false, "Alice\n\n- follows a rabbit\n- \xe0\xa4\x85\xe0\xa4\xb2\xe0\xa4\xbf\xe0\xa4\xb8"}};
  const auto parsed = roundTrip(messages);
  ASSERT_EQ(parsed.size(), 2u);
  EXPECT_EQ(parsed[0].text, messages[0].text);
  EXPECT_EQ(parsed[1].text, messages[1].text);
}

TEST(ChatTranscript, RejectsOtherVersionsAndGarbage) {
  std::vector<aichat::Message> parsed;
  EXPECT_FALSE(aichat::parse("{\"version\":99,\"messages\":[]}", 27, parsed));
  EXPECT_FALSE(aichat::parse("not json", 8, parsed));
  EXPECT_FALSE(aichat::parse("", 0, parsed));
}

TEST(ChatTranscript, DropsOversizedAndUnknownEntries) {
  const std::string big(aichat::MAX_MESSAGE_BYTES + 1, 'x');
  const std::string json =
      R"({"version":1,"messages":[{"role":"user","text":")" + big +
      R"("},{"role":"system","text":"ignored"},{"role":"assistant","text":""},{"role":"assistant","text":"kept"}]})";
  std::vector<aichat::Message> parsed;
  ASSERT_TRUE(aichat::parse(json.data(), json.size(), parsed));
  ASSERT_EQ(parsed.size(), 1u);
  EXPECT_EQ(parsed[0].text, "kept");
}

TEST(ChatTranscript, TrimDropsOldestUntilBothLimitsFit) {
  std::vector<aichat::Message> messages;
  for (size_t i = 0; i < aichat::MAX_MESSAGES + 6; ++i) {
    messages.push_back(aichat::Message{i % 2 == 0, std::string(1000, 'a')});
  }
  aichat::trim(messages);
  EXPECT_LE(messages.size(), aichat::MAX_MESSAGES);
  size_t total = 0;
  for (const auto& message : messages) total += message.text.size();
  EXPECT_LE(total, aichat::MAX_TOTAL_BYTES);
}
