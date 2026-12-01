#include <JsonStreamValidator.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(JsonStreamValidator, AcceptsValidDocumentsAcrossChunks) {
  for (const std::string input :
       {R"({"data":[]})", R"({"a":-1.2e+3,"b":[true,false,null,"a\u0041"]})", "{\"data\":[]} \r\n"}) {
    JsonStreamValidator validator;
    for (const char c : input) ASSERT_TRUE(validator.feed(c)) << input;
    EXPECT_TRUE(validator.complete()) << input;
  }
}

TEST(JsonStreamValidator, RejectsMalformedAndTruncatedDocuments) {
  for (const std::string input : {R"({"data":[]])", R"({"data":[]} ")", R"({"a":1 "b":2})", R"({"a":01})",
                                  R"({"a":1.})", R"({"a":[1,]})", R"({"a":truee})", R"({"a":"\q"})"}) {
    JsonStreamValidator validator;
    bool accepted = true;
    for (const char c : input) {
      if (!validator.feed(c)) {
        accepted = false;
        break;
      }
    }
    EXPECT_FALSE(accepted && validator.complete()) << input;
  }
}

TEST(JsonStreamValidator, AcceptsScalarNumbersAtEndOfInput) {
  for (const std::string input : {"0", "-12", "1.5e2"}) {
    JsonStreamValidator validator;
    for (char c : input) ASSERT_TRUE(validator.feed(c));
    EXPECT_TRUE(validator.complete()) << input;
  }
  for (const std::string input : {"-", "1.", "1e"}) {
    JsonStreamValidator validator;
    for (char c : input) ASSERT_TRUE(validator.feed(c));
    EXPECT_FALSE(validator.complete()) << input;
  }
}

TEST(JsonStreamValidator, ChecksUtf8AcrossChunks) {
  for (const std::string input : {std::string("\"\xc3\xa9\""), std::string("\"\xf0\x9f\x98\x80\"")}) {
    JsonStreamValidator validator;
    for (char c : input) ASSERT_TRUE(validator.feed(c));
    EXPECT_TRUE(validator.complete());
  }
  for (const std::string input : {std::string("\"\x80\""), std::string("\"\xc0\x80\""), std::string("\"\xed\xa0\x80\""),
                                  std::string("\"\xe2\"")}) {
    JsonStreamValidator validator;
    bool valid = true;
    for (char c : input)
      if (!validator.feed(c)) {
        valid = false;
        break;
      }
    EXPECT_FALSE(valid && validator.complete());
  }
}
