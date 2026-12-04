#include <AiPrompts.h>
#include <gtest/gtest.h>

#include <string>

TEST(AiPromptExplain, BuildsAnItalicPreviewOfTheFirstCharacters) {
  const std::string message = ai::prompt::explainMessage("Alice was beginning to get tired.", 5);
  // Five characters in italics, an ellipsis, then the instruction.
  EXPECT_EQ(message.find("*Alice"), 0u) << message;
  EXPECT_NE(message.find("Explain this passage briefly"), std::string::npos) << message;
  EXPECT_EQ(message.find("beginning"), std::string::npos) << message;
}

TEST(AiPromptExplain, NeverSplitsAMultibyteCharacter) {
  // Four Euro signs: asking for two characters must yield exactly two.
  const std::string passage = "\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC";
  const std::string message = ai::prompt::explainMessage(passage, 2);
  EXPECT_EQ(message.rfind("*\xE2\x82\xAC\xE2\x82\xAC", 0), 0u) << message;
}

TEST(AiPromptExplain, HandlesAPassageShorterThanThePreview) {
  const std::string message = ai::prompt::explainMessage("short", 60);
  EXPECT_EQ(message.find("*short"), 0u) << message;
  EXPECT_NE(message.find("Explain this passage briefly"), std::string::npos) << message;
}
