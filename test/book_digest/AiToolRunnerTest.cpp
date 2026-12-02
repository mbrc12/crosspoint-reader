#include <AiToolCalls.h>
#include <AiToolRunner.h>
#include <ArduinoJson.h>
#include <BookDigest.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {
constexpr char kText[] = "Alice was beginning to get very tired of sitting by her sister.";

struct Book {
  HalFile indexFile;
  HalFile textFile;

  bool build() {
    bookdigest::DigestBuilder builder(indexFile, textFile);
    if (!builder.begin(2)) return false;
    if (!builder.beginChapter(0, "Down the Rabbit-Hole")) return false;
    if (!builder.append(kText, sizeof(kText) - 1)) return false;
    if (!builder.endChapter()) return false;
    if (!builder.beginChapter(1, "The Pool of Tears")) return false;
    if (!builder.append(kText, sizeof(kText) - 1)) return false;
    if (!builder.endChapter()) return false;
    return builder.finish();
  }
};

std::string callJson(const char* name, const char* arguments) {
  AiToolCalls calls;
  calls.reset();
  char event[512];
  snprintf(
      event, sizeof(event),
      R"({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"c1","function":{"name":"%s","arguments":"%s"}}]}}]})",
      name, arguments);
  EXPECT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event, strlen(event)));
  return event;
}
}  // namespace

TEST(AiToolRunner, ReadsARangeAndEchoesIt) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolRunner runner(digest, ai::Boundary{1, sizeof(kText)});

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("read_ranges", R"({\"ranges\":[{\"chapter\":0,\"start\":0,\"end\":5}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  ASSERT_EQ(results.size(), 1u);
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"text\":\"Alice\""), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"chapter\":0"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(AiToolRunner, RefusesTextBeyondTheReadingBoundary) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  // The reader has reached chapter 0 and character 10.
  ai::ToolRunner runner(digest, ai::Boundary{0, 10});

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("read_ranges", R"({\"ranges\":[{\"chapter\":0,\"start\":20,\"end\":30}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  ASSERT_EQ(results.size(), 1u);
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("spoiler_limit"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("tired"), std::string::npos)
      << std::string(results[0].data(), results[0].size());

  // A later chapter is refused outright.
  AiToolCalls later;
  later.reset();
  const std::string laterEvent = callJson("read_ranges", R"({\"ranges\":[{\"chapter\":1,\"start\":0,\"end\":5}]})");
  ASSERT_TRUE(later.feed(AiToolCalls::Format::OpenAi, laterEvent.data(), laterEvent.size()));
  ASSERT_TRUE(runner.run(later, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("spoiler_limit"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(AiToolRunner, ClampsAndCapsRanges) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolLimits limits;
  limits.maxRangeChars = 5;
  ai::ToolRunner runner(digest, ai::Boundary{1, sizeof(kText)}, limits);

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("read_ranges", R"({\"ranges\":[{\"chapter\":0,\"start\":0,\"end\":60}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"clamped\":true"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"text\":\"Alice\""), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(AiToolRunner, ListsChaptersWithoutText) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolRunner runner(digest, ai::Boundary{1, sizeof(kText)});

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("list_chapters", "{}");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("Down the Rabbit-Hole"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("Alice was beginning"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(AiToolRunner, ReportsUnknownToolsAndBadArguments) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolRunner runner(digest, ai::Boundary{1, sizeof(kText)});

  AiToolCalls calls;
  calls.reset();
  const std::string unknown = callJson("delete_book", "{}");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, unknown.data(), unknown.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("unknown_tool"), std::string::npos);

  AiToolCalls bad;
  bad.reset();
  const std::string badArgs = callJson("read_ranges", "not-an-object");
  ASSERT_TRUE(bad.feed(AiToolCalls::Format::OpenAi, badArgs.data(), badArgs.size()));
  ASSERT_TRUE(runner.run(bad, results));
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("bad_arguments"), std::string::npos);
}

TEST(AiToolRunner, RejectsOutOfRangeArgumentsInsteadOfWrapping) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  ai::ToolRunner runner(digest, ai::Boundary{1, sizeof(kText)});

  // 65536 would wrap to chapter 0 if it were cast instead of validated.
  const char* arguments[] = {
      R"({\"ranges\":[{\"chapter\":65536,\"start\":0,\"end\":5}]})",
      R"({\"ranges\":[{\"chapter\":-1,\"start\":0,\"end\":5}]})",
      R"({\"ranges\":[{\"chapter\":0,\"start\":10,\"end\":5}]})",
  };
  for (const char* argument : arguments) {
    AiToolCalls calls;
    calls.reset();
    const std::string event = callJson("read_ranges", argument);
    ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
    std::vector<ai::ToolOutput> results;
    ASSERT_TRUE(runner.run(calls, results));
    ASSERT_EQ(results.size(), 1u);
    EXPECT_NE(std::string(results[0].data(), results[0].size()).find("bad_arguments"), std::string::npos)
        << std::string(results[0].data(), results[0].size());
    EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("Alice"), std::string::npos)
        << std::string(results[0].data(), results[0].size());
  }
}

TEST(AiToolRunner, HidesChaptersBeyondTheReadingBoundary) {
  Book book;
  ASSERT_TRUE(book.build());
  bookdigest::BookDigest digest(book.indexFile, book.textFile);
  ASSERT_TRUE(digest.open());
  // Only chapter 0, first 10 characters, has been read.
  ai::ToolRunner runner(digest, ai::Boundary{0, 10});

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("list_chapters", "{}");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  ASSERT_EQ(results.size(), 1u);
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("Down the Rabbit-Hole"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  EXPECT_EQ(std::string(results[0].data(), results[0].size()).find("The Pool of Tears"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
  // The boundary chapter reports only what was reached, not the whole chapter.
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"chars\":10"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}

TEST(AiToolRunner, EchoesTheReturnedCodepointCount) {
  HalFile index;
  HalFile text;
  bookdigest::DigestBuilder builder(index, text);
  ASSERT_TRUE(builder.begin(1));
  ASSERT_TRUE(builder.beginChapter(0, "Unicode"));
  const char euro[] = "\xE2\x82\xAC";
  ASSERT_TRUE(builder.append(euro, 3));
  ASSERT_TRUE(builder.append(euro, 3));
  ASSERT_TRUE(builder.endChapter());
  ASSERT_TRUE(builder.finish());
  bookdigest::BookDigest digest(index, text);
  ASSERT_TRUE(digest.open());
  ai::ToolRunner runner(digest, ai::Boundary{0, 2});

  AiToolCalls calls;
  calls.reset();
  const std::string event = callJson("read_ranges", R"({\"ranges\":[{\"chapter\":0,\"start\":0,\"end\":2}]})");
  ASSERT_TRUE(calls.feed(AiToolCalls::Format::OpenAi, event.data(), event.size()));
  std::vector<ai::ToolOutput> results;
  ASSERT_TRUE(runner.run(calls, results));
  // Two codepoints of three bytes each: the echoed end must be 2, not 6.
  EXPECT_NE(std::string(results[0].data(), results[0].size()).find("\"end\":2"), std::string::npos)
      << std::string(results[0].data(), results[0].size());
}
