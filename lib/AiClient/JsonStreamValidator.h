#pragma once

#include <cstddef>
#include <cstdint>

// Validates JSON grammar incrementally without retaining the response body.
class JsonStreamValidator {
 public:
  bool feed(char value);
  bool complete() const;

 private:
  enum class Expect : uint8_t {
    RootValue,
    RootEnd,
    ObjectFirstKey,
    ObjectKey,
    ObjectColon,
    ObjectValue,
    ObjectEnd,
    ArrayFirstValue,
    ArrayValue,
    ArrayEnd
  };
  enum class Token : uint8_t { None, String, Escape, Unicode, Number, Literal };
  enum class Number : uint8_t { Minus, Zero, Integer, Dot, Fraction, Exponent, ExponentSign, ExponentDigits };

  bool startValue(char value);
  bool finishValue();
  bool consumeNumber(char value, bool& consumed);
  bool push(Expect value);
  static bool whitespace(char value);
  static bool digit(char value);

  static constexpr size_t MAX_DEPTH = 32;
  Expect stack[MAX_DEPTH + 1] = {Expect::RootValue};
  size_t depth = 0;
  Token token = Token::None;
  Number number = Number::Zero;
  const char* literal = nullptr;
  uint8_t literalIndex = 0;
  uint8_t unicodeRemaining = 0;
  uint8_t utf8Remaining = 0;
  uint8_t utf8Min = 0x80;
  uint8_t utf8Max = 0xbf;
  size_t keyBytes = 0;
  bool stringIsKey = false;
  bool failed = false;
};
