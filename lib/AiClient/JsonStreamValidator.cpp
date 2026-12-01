#include "JsonStreamValidator.h"

bool JsonStreamValidator::whitespace(const char value) {
  return value == ' ' || value == '\n' || value == '\r' || value == '\t';
}
bool JsonStreamValidator::digit(const char value) { return value >= '0' && value <= '9'; }

bool JsonStreamValidator::push(const Expect value) {
  if (depth == MAX_DEPTH) return false;
  stack[++depth] = value;
  return true;
}

bool JsonStreamValidator::finishValue() {
  switch (stack[depth]) {
    case Expect::RootValue:
      stack[depth] = Expect::RootEnd;
      return true;
    case Expect::ObjectValue:
      stack[depth] = Expect::ObjectEnd;
      return true;
    case Expect::ArrayFirstValue:
    case Expect::ArrayValue:
      stack[depth] = Expect::ArrayEnd;
      return true;
    case Expect::RootEnd:
    case Expect::ObjectFirstKey:
    case Expect::ObjectKey:
    case Expect::ObjectColon:
    case Expect::ObjectEnd:
    case Expect::ArrayEnd:
      return false;
  }
  return false;
}

bool JsonStreamValidator::startValue(const char value) {
  if (value == '{') return push(Expect::ObjectFirstKey);
  if (value == '[') return push(Expect::ArrayFirstValue);
  if (value == '"') {
    token = Token::String;
    stringIsKey = false;
    return true;
  }
  if (value == '-' || digit(value)) {
    token = Token::Number;
    number = value == '-' ? Number::Minus : value == '0' ? Number::Zero : Number::Integer;
    return true;
  }
  if (value == 't' || value == 'f' || value == 'n') {
    token = Token::Literal;
    literal = value == 't' ? "true" : value == 'f' ? "false" : "null";
    literalIndex = 1;
    return true;
  }
  return false;
}

bool JsonStreamValidator::consumeNumber(const char value, bool& consumed) {
  consumed = true;
  switch (number) {
    case Number::Minus:
      if (value == '0')
        number = Number::Zero;
      else if (value >= '1' && value <= '9')
        number = Number::Integer;
      else
        return false;
      return true;
    case Number::Zero:
      if (value == '.')
        number = Number::Dot;
      else if (value == 'e' || value == 'E')
        number = Number::Exponent;
      else if (digit(value))
        return false;
      else
        consumed = false;
      return true;
    case Number::Integer:
      if (digit(value)) return true;
      if (value == '.')
        number = Number::Dot;
      else if (value == 'e' || value == 'E')
        number = Number::Exponent;
      else
        consumed = false;
      return true;
    case Number::Dot:
      if (!digit(value)) return false;
      number = Number::Fraction;
      return true;
    case Number::Fraction:
      if (digit(value)) return true;
      if (value == 'e' || value == 'E')
        number = Number::Exponent;
      else
        consumed = false;
      return true;
    case Number::Exponent:
      if (value == '+' || value == '-')
        number = Number::ExponentSign;
      else if (digit(value))
        number = Number::ExponentDigits;
      else
        return false;
      return true;
    case Number::ExponentSign:
      if (!digit(value)) return false;
      number = Number::ExponentDigits;
      return true;
    case Number::ExponentDigits:
      if (!digit(value)) consumed = false;
      return true;
  }
  return false;
}

bool JsonStreamValidator::feed(const char value) {
  if (failed) return false;
  if (stringIsKey && (token == Token::String || token == Token::Escape || token == Token::Unicode) &&
      !(token == Token::String && utf8Remaining == 0 && value == '"')) {
    if (++keyBytes > 2047) return !(failed = true);
  }
  if (token == Token::String) {
    const auto byte = static_cast<unsigned char>(value);
    if (utf8Remaining) {
      if (byte < utf8Min || byte > utf8Max) return !(failed = true);
      --utf8Remaining;
      utf8Min = 0x80;
      utf8Max = 0xbf;
    } else if (byte >= 0x80) {
      if (byte >= 0xc2 && byte <= 0xdf) {
        utf8Remaining = 1;
      } else if (byte >= 0xe0 && byte <= 0xef) {
        utf8Remaining = 2;
        if (byte == 0xe0) utf8Min = 0xa0;
        if (byte == 0xed) utf8Max = 0x9f;
      } else if (byte >= 0xf0 && byte <= 0xf4) {
        utf8Remaining = 3;
        if (byte == 0xf0) utf8Min = 0x90;
        if (byte == 0xf4) utf8Max = 0x8f;
      } else {
        failed = true;
      }
    } else if (value == '"') {
      token = Token::None;
      failed = stringIsKey ? (stack[depth] = Expect::ObjectColon, false) : !finishValue();
      stringIsKey = false;
    } else if (value == '\\') {
      token = Token::Escape;
    } else if (byte < 0x20) {
      failed = true;
    }
    return !failed;
  }
  if (token == Token::Escape) {
    if (value == 'u') {
      unicodeRemaining = 4;
      token = Token::Unicode;
    } else if (value == '"' || value == '\\' || value == '/' || value == 'b' || value == 'f' || value == 'n' ||
               value == 'r' || value == 't') {
      token = Token::String;
    } else {
      failed = true;
    }
    return !failed;
  }
  if (token == Token::Unicode) {
    const bool hex = digit(value) || (value >= 'a' && value <= 'f') || (value >= 'A' && value <= 'F');
    if (!hex)
      failed = true;
    else if (--unicodeRemaining == 0)
      token = Token::String;
    return !failed;
  }
  if (token == Token::Literal) {
    if (value != literal[literalIndex++])
      failed = true;
    else if (literal[literalIndex] == '\0') {
      token = Token::None;
      failed = !finishValue();
    }
    return !failed;
  }
  if (token == Token::Number) {
    bool consumed = false;
    if (!consumeNumber(value, consumed)) return !(failed = true);
    if (consumed) return true;
    token = Token::None;
    if (!finishValue()) return !(failed = true);
  }
  if (whitespace(value)) return true;
  switch (stack[depth]) {
    case Expect::RootValue:
    case Expect::ObjectValue:
    case Expect::ArrayValue:
      failed = !startValue(value);
      break;
    case Expect::ArrayFirstValue:
      if (value == ']') {
        --depth;
        failed = !finishValue();
      } else {
        failed = !startValue(value);
      }
      break;
    case Expect::ObjectFirstKey:
    case Expect::ObjectKey:
      if (value == '}' && stack[depth] == Expect::ObjectFirstKey) {
        --depth;
        failed = !finishValue();
      } else if (value == '"') {
        token = Token::String;
        stringIsKey = true;
        keyBytes = 0;
      } else {
        failed = true;
      }
      break;
    case Expect::ObjectColon:
      if (value == ':')
        stack[depth] = Expect::ObjectValue;
      else
        failed = true;
      break;
    case Expect::ObjectEnd:
      if (value == ',')
        stack[depth] = Expect::ObjectKey;
      else if (value == '}') {
        --depth;
        failed = !finishValue();
      } else
        failed = true;
      break;
    case Expect::ArrayEnd:
      if (value == ',')
        stack[depth] = Expect::ArrayValue;
      else if (value == ']') {
        --depth;
        failed = !finishValue();
      } else
        failed = true;
      break;
    case Expect::RootEnd:
      failed = true;
      break;
  }
  return !failed;
}

bool JsonStreamValidator::complete() const {
  if (failed || depth != 0) return false;
  if (token == Token::None) return stack[0] == Expect::RootEnd;
  return token == Token::Number && stack[0] == Expect::RootValue &&
         (number == Number::Zero || number == Number::Integer || number == Number::Fraction ||
          number == Number::ExponentDigits);
}
