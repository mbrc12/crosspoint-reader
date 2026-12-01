#include <AiStreamDecoder.h>
#include <gtest/gtest.h>

#include <string>

namespace {
bool append(void* context, const char* value, size_t length) {
  static_cast<std::string*>(context)->append(value, length);
  return true;
}
bool rejectDelta(void*, const char*, size_t) { return false; }

bool decode(const AiStreamDecoder::Format format, const std::string& stream, std::string& output,
            const bool bytewise = false) {
  AiStreamDecoder decoder(format, append, &output);
  if (bytewise) {
    for (char c : stream) {
      if (!decoder.feed(&c, 1)) return false;
    }
  } else if (!decoder.feed(stream.data(), stream.size())) {
    return false;
  }
  return decoder.complete();
}

const std::string kOpenAiDone = "data: [DONE]\n\n";
const std::string kAnthropicStart = "event: message_start\ndata: {\"type\":\"message_start\"}\n\n";
}  // namespace

TEST(AiStreamDecoder, DecodesOpenAiWithWholeAndByteChunks) {
  const std::string stream =
      "data: {\"choices\":[{\"delta\":{\"content\":\"Hello\"}}]}\r\n\r\n"
      "data: {\"choices\":[{\"delta\":{\"content\":\" world\"}}]}\n\n" +
      kOpenAiDone;
  for (const bool bytewise : {false, true}) {
    std::string output;
    ASSERT_TRUE(decode(AiStreamDecoder::Format::OpenAi, stream, output, bytewise));
    EXPECT_EQ(output, "Hello world");
  }
}

TEST(AiStreamDecoder, DecodesAnthropicTextDeltaAfterStart) {
  const std::string stream = kAnthropicStart +
                             "event: content_block_delta\n"
                             "data: {\"type\":\"content_block_delta\",\"index\":0,"
                             "\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi\"}}\n\n"
                             "data: {\"type\":\"message_stop\"}\n\n";
  std::string output;
  ASSERT_TRUE(decode(AiStreamDecoder::Format::Anthropic, stream, output));
  EXPECT_EQ(output, "Hi");
}

TEST(AiStreamDecoder, HandlesMultilineDataAndRequiresTerminalEvent) {
  const std::string stream =
      "data: {\"choices\":\n"
      "data: [{\"delta\":{\"content\":\"part\"}}]}\n\n";
  std::string output;
  EXPECT_FALSE(decode(AiStreamDecoder::Format::OpenAi, stream, output));
  EXPECT_EQ(output, "part");
}

TEST(AiStreamDecoder, RejectsErrorEventsAndCallbackFailure) {
  std::string output;
  EXPECT_FALSE(
      decode(AiStreamDecoder::Format::OpenAi, "data: {\"error\":{\"message\":\"bad\"}}\n\n" + kOpenAiDone, output));
  EXPECT_FALSE(decode(AiStreamDecoder::Format::OpenAi, "data: {\"error\":\"bad\"}\n\n" + kOpenAiDone, output));

  std::string ignored;
  AiStreamDecoder rejecting(AiStreamDecoder::Format::OpenAi, rejectDelta, &ignored);
  const std::string delta = "data: {\"choices\":[{\"delta\":{\"content\":\"text\"}}]}\n\n";
  EXPECT_FALSE(rejecting.feed(delta.data(), delta.size()));
  EXPECT_TRUE(rejecting.cancelled());
}

TEST(AiStreamDecoder, DoneInsideTextIsNotATerminator) {
  const std::string stream = "data: {\"choices\":[{\"delta\":{\"content\":\"[DONE]\"}}]}\n\n";
  std::string output;
  EXPECT_FALSE(decode(AiStreamDecoder::Format::OpenAi, stream, output));
  EXPECT_EQ(output, "[DONE]");
}

TEST(AiStreamDecoder, IgnoresContentOutsideChoicesPath) {
  const std::string stream = "data: {\"unrelated\":[{\"delta\":{\"content\":\"spoof\"}}]}\n\n" + kOpenAiDone;
  std::string output;
  ASSERT_TRUE(decode(AiStreamDecoder::Format::OpenAi, stream, output));
  EXPECT_TRUE(output.empty());
}

TEST(AiStreamDecoder, ReportsOnlyTheFirstChoice) {
  const std::string stream =
      "data: {\"choices\":[{\"delta\":{\"content\":\"first\"}},"
      "{\"delta\":{\"content\":\"second\"}}]}\n\n" +
      kOpenAiDone;
  std::string output;
  ASSERT_TRUE(decode(AiStreamDecoder::Format::OpenAi, stream, output));
  EXPECT_EQ(output, "first");
}

TEST(AiStreamDecoder, RejectsAnthropicOutOfOrderAndNonTextDeltas) {
  std::string output;
  EXPECT_FALSE(decode(AiStreamDecoder::Format::Anthropic, "data: {\"type\":\"message_stop\"}\n\n", output));
  EXPECT_FALSE(decode(AiStreamDecoder::Format::Anthropic,
                      "data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"x\"}}\n\n",
                      output));
  EXPECT_TRUE(output.empty());
  const std::string signature = kAnthropicStart +
                                "data: {\"type\":\"content_block_delta\",\"delta\":"
                                "{\"type\":\"signature_delta\",\"text\":\"spoof\"}}\n\n"
                                "data: {\"type\":\"message_stop\"}\n\n";
  std::string signatures;
  ASSERT_TRUE(decode(AiStreamDecoder::Format::Anthropic, signature, signatures));
  EXPECT_TRUE(signatures.empty());
}

TEST(AiStreamDecoder, RejectsDuplicateTypeFields) {
  const std::string stream = "data: {\"type\":\"message_start\",\"type\":false}\n\n";
  std::string output;
  EXPECT_FALSE(decode(AiStreamDecoder::Format::Anthropic, stream, output));
}

TEST(AiStreamDecoder, EmptyDataLineDoesNotProduceDone) {
  const std::string stream = "data:\ndata: [DONE]\n\n";
  std::string output;
  EXPECT_FALSE(decode(AiStreamDecoder::Format::OpenAi, stream, output));
}
