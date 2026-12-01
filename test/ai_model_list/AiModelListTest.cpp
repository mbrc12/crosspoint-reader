#include <ModelListParser.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {
using Models = std::vector<std::pair<std::string, std::string>>;
bool collect(void* context, const char* id, const char* label) {
  static_cast<Models*>(context)->emplace_back(id, label);
  return true;
}
bool reject(void*, const char*, const char*) { return false; }
}  // namespace

TEST(AiModelList, OpenAiStyleChunked) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input =
      R"({"object":"list","data":[{"id":"alpha","name":"Alpha","nested":{"id":"ignored"}},{"id":"beta"}]})";
  for (char c : input) ASSERT_TRUE(parser.feed(&c, 1));
  ASSERT_TRUE(parser.complete());
  ASSERT_EQ(models.size(), 2u);
  EXPECT_EQ(models[0], std::make_pair(std::string("alpha"), std::string("Alpha")));
  EXPECT_EQ(models[1], std::make_pair(std::string("beta"), std::string("beta")));
}

TEST(AiModelList, ChatGptShowsOnlyVisibleModels) {
  Models models;
  ModelListParser parser(ModelListParser::Format::ChatGpt, collect, &models);
  const std::string input =
      R"({"models":[{"slug":"m1","display_name":"Model One","visibility":"list"},{"slug":"hidden","visibility":"hide"}]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  ASSERT_TRUE(parser.complete());
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0], std::make_pair(std::string("m1"), std::string("Model One")));
}

TEST(AiModelList, TruncatedDocumentIsIncomplete) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input = R"({"data":[{"id":"alpha"}])";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  EXPECT_FALSE(parser.complete());
}

TEST(AiModelList, CallbackCanStopParsing) {
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, reject, nullptr);
  const std::string input = R"({"data":[{"id":"alpha"}]})";
  EXPECT_FALSE(parser.feed(input.data(), input.size()));
  EXPECT_FALSE(parser.complete());
}

TEST(AiModelList, AllowsTrailingWhitespaceInSeparateChunks) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input = R"({"data":[]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  ASSERT_TRUE(parser.feed(" \n", 2));
  EXPECT_TRUE(parser.complete());
}

TEST(AiModelList, RejectsEmbeddedNulInIdentifiersAndVisibility) {
  Models models;
  ModelListParser parser(ModelListParser::Format::ChatGpt, collect, &models);
  const std::string input =
      R"({"models":[{"slug":"a\u0000b","visibility":"list"},{"slug":"c","visibility":"list\u0000hidden"}]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  EXPECT_TRUE(parser.complete());
  EXPECT_TRUE(models.empty());
}

TEST(AiModelList, ParsesOptionalRealCatalogFixture) {
  const char* path = std::getenv("AI_MODEL_FIXTURE");
  if (!path) GTEST_SKIP() << "AI_MODEL_FIXTURE not set";
  std::ifstream stream(path);
  ASSERT_TRUE(stream.good());
  const std::string input{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  for (size_t offset = 0; offset < input.size(); offset += 113) {
    const size_t length = std::min<size_t>(113, input.size() - offset);
    ASSERT_TRUE(parser.feed(input.data() + offset, length)) << offset;
  }
  ASSERT_TRUE(parser.complete());
  EXPECT_GT(models.size(), 0u);
  for (const auto& model : models) {
    EXPECT_EQ(model.first.find("embedding"), std::string::npos) << model.first;
    EXPECT_EQ(model.first.find("-decision"), std::string::npos) << model.first;
  }
}

TEST(AiModelList, StopsCallingAfterRejection) {
  unsigned count = 0;
  const auto callback = [](void* context, const char*, const char*) {
    ++*static_cast<unsigned*>(context);
    return false;
  };
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, callback, &count);
  const std::string input = R"({"data":[{"id":"a"},{"id":"b"}]})";
  EXPECT_FALSE(parser.feed(input.data(), input.size()));
  EXPECT_EQ(count, 1u);
}

TEST(AiModelList, RejectsOversizedKeysWithoutMisassigningModelIds) {
  for (size_t length : {size_t{2048}, size_t{4096}}) {
    Models models;
    ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
    const std::string input = R"({"data":[{"id":null,")" + std::string(length, 'k') + R"(":"injected"}]})";
    EXPECT_FALSE(parser.feed(input.data(), input.size()));
    EXPECT_FALSE(parser.complete());
    EXPECT_TRUE(models.empty());
  }
}

TEST(AiModelList, NullIdDoesNotConsumeAnUnrelatedValue) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input = R"({"data":[{"id":null,"other":"injected"}]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  EXPECT_TRUE(parser.complete());
  EXPECT_TRUE(models.empty());
}

TEST(AiModelList, DropsLabelledNonChatEntries) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input = R"({"data":[
    {"id":"chat-model","type":"chat"},
    {"id":"jev-1.14","type":"decision"},
    {"id":"text-embedding-3-small","type":"embedding"},
    {"id":"unlabelled-chat"}]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  ASSERT_TRUE(parser.complete());
  ASSERT_EQ(models.size(), 2u);
  EXPECT_EQ(models[0].first, "chat-model");
  EXPECT_EQ(models[1].first, "unlabelled-chat");
}

TEST(AiModelList, DropsUnlabelledNonChatIds) {
  Models models;
  ModelListParser parser(ModelListParser::Format::OpenAiCompatible, collect, &models);
  const std::string input = R"({"data":[
    {"id":"gpt-6-luna"},
    {"id":"text-embedding-3-small"},
    {"id":"whisper-1"},
    {"id":"tts-1"},
    {"id":"gpt-6-luna-decision"}]})";
  ASSERT_TRUE(parser.feed(input.data(), input.size()));
  ASSERT_TRUE(parser.complete());
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].first, "gpt-6-luna");
}
