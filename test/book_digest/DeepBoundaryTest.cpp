#include <AiToolCalls.h>
#include <AiToolRunner.h>
#include <BookDigest.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>
namespace {
struct Book {
  HalFile indexFile;
  HalFile textFile;
  bool build(int chapters) {
    bookdigest::DigestBuilder builder(indexFile, textFile);
    if (!builder.begin(static_cast<uint16_t>(chapters))) return false;
    for (int i = 0; i < chapters; ++i) {
      if (!builder.beginChapter(static_cast<uint16_t>(i), "Chapter " + std::to_string(i))) return false;
      const std::string text = "text-of-chapter-" + std::to_string(i) + " ";
      for (int r = 0; r < 20; ++r) {
        if (!builder.append(text.data(), text.size())) return false;
      }
      if (!builder.endChapter()) return false;
    }
    return builder.finish();
  }
};
std::string call(const char* name, const char* args) {
  char event[512];
  snprintf(event, sizeof(event),
           R"({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"c","function":{"name":"%s","arguments":"%s"}}]}}]})",
           name, args);
  return event;
}
}  // namespace
TEST(DeepBoundary, ReadsEarlierChaptersFullyWhenDeepInBook) {
  Book book;
  ASSERT_TRUE(book.build(6));
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  // Reader is in chapter 4, 100 characters in.
  ai::ToolRunner runner(digest, ai::Boundary{4, 100});
  AiToolCalls calls;
  calls.reset();
  const std::string listEvent = call("list_chapters", "{}");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, listEvent.data(), listEvent.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  ASSERT_EQ(results.size(), 1u);
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("Chapter 0"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("Chapter 3"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("Chapter 4"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("Chapter 5"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"current\":true"), std::string::npos)
      << std::string(results[0].data(), results[0].size());

  AiToolCalls read;
  read.reset();
  const std::string readEvent = call("read_ranges", R"({\"ranges\":[{\"chapter\":2,\"start\":0,\"end\":20}]})");
  ASSERT_TRUE(read.feed(AiToolCalls::Format::OpenAi, readEvent.data(), readEvent.size()));
  ASSERT_TRUE(runner.run(read, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("text-of-chapter-2"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("spoiler_limit"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(DeepBoundary, BatchesRangesAcrossChaptersInOneCall) {
  Book book;
  ASSERT_TRUE(book.build(6));
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolLimits limits;
  limits.maxRangesPerCall = 8;
  limits.maxResultBytes = 64 * 1024;
  ai::ToolRunner runner(digest, ai::Boundary{4, 100}, limits);

  AiToolCalls calls;
  calls.reset();
  const std::string event = call(
      "read_ranges",
      R"({\"ranges\":[{\"chapter\":0,\"start\":0,\"end\":20},{\"chapter\":2,\"start\":0,\"end\":20},{\"chapter\":4,\"start\":0,\"end\":20}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  ASSERT_EQ(results.size(), 1u);
  // One result carries the whole list, three chapters in one call.
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("text-of-chapter-0"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("text-of-chapter-2"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("text-of-chapter-4"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(DeepBoundary, RespectsConfiguredRangeAndCallLimits) {
  Book book;
  ASSERT_TRUE(book.build(6));
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolLimits limits;
  limits.maxRangeChars = 16 * 1024;
  limits.maxResultBytes = 512 * 1024;
  limits.maxRangesPerCall = 32;
  ai::ToolRunner runner(digest, ai::Boundary{5, 1u << 30}, limits);

  AiToolCalls calls;
  calls.reset();
  // A range far larger than one chapter is clamped to the configured cap.
  const std::string event = call("read_ranges", R"({\"ranges\":[{\"chapter\":0,\"start\":0,\"end\":1000000}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  const std::string text(results[0].data(), results[0].size());
  EXPECT_NE(text.find("\"clamped\":true"), std::string::npos) << text;
  // Six small chapters are far under the 16K character cap.
  EXPECT_LT(text.size(), 16u * 1024u);
}
