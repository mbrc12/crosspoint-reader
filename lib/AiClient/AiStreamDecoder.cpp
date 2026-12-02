#include "AiStreamDecoder.h"

#include <cstring>

namespace {
bool equals(const char* text, const size_t length, const char* expected) {
  return strlen(expected) == length && memcmp(text, expected, length) == 0;
}

bool copyField(char* destination, const size_t capacity, const char* text, const size_t length) {
  if (length >= capacity) return false;
  memcpy(destination, text, length);
  destination[length] = '\0';
  return true;
}
}  // namespace

AiStreamDecoder::AiStreamDecoder(const Format format, const DeltaCallback callback, void* const context,
                                 const EventCallback onEvent)
    : format(format),
      callback(callback),
      onEvent(onEvent),
      context(context),
      callbacks{this,          onKey,       onString,     onNumber,   onBool,  onNull,
                onObjectStart, onObjectEnd, onArrayStart, onArrayEnd, onPrefix},
      parser(callbacks) {}

bool AiStreamDecoder::feed(const char* data, const size_t length) {
  if (failed) return false;
  for (size_t i = 0; i < length; ++i) {
    const char value = data[i];
    if (value == '\n' && lastWasCr) {
      lastWasCr = false;
      continue;
    }
    lastWasCr = value == '\r';
    if (value == '\n' || value == '\r') {
      if (!endLine()) return false;
    } else {
      if (lineLength == MAX_LINE) return !(failed = true);
      line[lineLength++] = value;
    }
  }
  return true;
}

bool AiStreamDecoder::complete() const { return !failed && done && lineLength == 0 && eventLength == 0; }

bool AiStreamDecoder::endLine() {
  if (lineLength == 0) return dispatch();
  bool isData = false;
  if (lineLength >= 5 && memcmp(line, "data:", 5) == 0) {
    isData = true;
    size_t start = 5;
    if (start < lineLength && line[start] == ' ') ++start;
    appendData(line + start, lineLength - start);
  } else if (lineLength == 4 && memcmp(line, "data", 4) == 0) {
    isData = true;
    appendData(line, 0);
  }
  lineLength = 0;
  return isData ? !failed : true;
}

void AiStreamDecoder::appendData(const char* text, const size_t length) {
  if (failed) return;
  // A repeated data field is one event joined by newlines; an empty first field
  // still contributes the leading newline that makes it non-terminal.
  const size_t separator = dataSeen ? 1 : 0;
  if (separator + length > MAX_EVENT - eventLength) {
    failed = true;
    return;
  }
  if (separator) event[eventLength++] = '\n';
  memcpy(event + eventLength, text, length);
  eventLength += length;
  dataSeen = true;
}

bool AiStreamDecoder::dispatch() {
  if (eventLength == 0 && !dataSeen) return true;
  if (done) return !(failed = true);
  event[eventLength] = '\0';
  const size_t length = eventLength;
  const bool terminalSentinel = format == Format::OpenAi && dataSeen && equals(event, length, "[DONE]");
  parser.reset();
  validator = {};
  resetEvent();
  if (terminalSentinel) {
    done = true;
    return true;
  }
  for (size_t i = 0; i < length; ++i) {
    if (!validator.feed(event[i])) return !(failed = true);
    parser.feed(event + i, 1);
    if (parser.hasError() || failed) return !(failed = true);
  }
  if (!validator.complete() || depth != 0) return !(failed = true);
  if (onEvent != nullptr && length > 0 && !onEvent(context, event, length)) {
    callbackStopped = true;
    return !(failed = true);
  }
  if (format == Format::Anthropic) {
    if (strcmp(type, "message_start") == 0) started = true;
    if (strcmp(type, "message_stop") == 0) {
      if (!started) return !(failed = true);
      done = true;
    }
  } else {
    started = true;
  }
  eventLength = 0;
  return true;
}

void AiStreamDecoder::resetEvent() {
  eventLength = 0;
  dataSeen = false;
  depth = 0;
  field = Field::None;
  type[0] = '\0';
  deltaType[0] = '\0';
  choiceIndex = 0;
  memset(stack, 0, sizeof(stack));
  memset(elements, 0, sizeof(elements));
}

void AiStreamDecoder::startContainer(const Role role) {
  if (depth < MAX_DEPTH) {
    stack[depth] = role;
    elements[depth] = 0;
  }
  ++depth;
}

bool AiStreamDecoder::emit(const char* text, const size_t length) {
  if (!callback || length == 0) return true;
  if (length > MAX_DELTA) return false;
  if (!callback(context, text, length)) {
    callbackStopped = true;
    return false;
  }
  return true;
}

void AiStreamDecoder::onKey(void* context, const char* text, const size_t length) {
  auto& self = *static_cast<AiStreamDecoder*>(context);
  self.field = Field::None;
  switch (self.role()) {
    case Role::Root:
      if (self.depth != 1) break;
      if (equals(text, length, "type"))
        self.field = Field::Type;
      else if (equals(text, length, "error"))
        self.field = Field::Error;
      else if (equals(text, length, "choices") && self.format == Format::OpenAi)
        self.field = Field::Choices;
      else if (equals(text, length, "delta") && self.format == Format::Anthropic)
        self.field = Field::Delta;
      break;
    case Role::Choice:
      if (equals(text, length, "delta")) self.field = Field::Delta;
      break;
    case Role::Delta:
      if (equals(text, length, "content"))
        self.field = Field::Content;
      else if (equals(text, length, "text"))
        self.field = Field::Text;
      else if (equals(text, length, "type"))
        self.field = Field::Type;
      break;
    case Role::None:
    case Role::Choices:
    case Role::List:
    case Role::Error:
    case Role::Other:
      break;
  }
}

void AiStreamDecoder::onString(void* context, const char* text, const size_t length) {
  auto& self = *static_cast<AiStreamDecoder*>(context);
  const Field field = self.field;
  const Role role = self.role();
  self.field = Field::None;
  switch (field) {
    case Field::Type:
      if (self.depth == 1) {
        if (self.type[0] || !copyField(self.type, sizeof(self.type), text, length))
          self.failed = true;
        else if (strcmp(self.type, "error") == 0)
          self.failed = true;
      } else if (role == Role::Delta) {
        if (self.deltaType[0] || !copyField(self.deltaType, sizeof(self.deltaType), text, length)) self.failed = true;
      } else {
        self.failed = true;
      }
      break;
    case Field::Content:
      if (role != Role::Delta || self.choiceIndex != 0) break;
      if (!self.emit(text, length)) self.failed = true;
      break;
    case Field::Text:
      if (role != Role::Delta || !self.started || strcmp(self.deltaType, "text_delta") != 0) break;
      if (!self.emit(text, length)) self.failed = true;
      break;
    case Field::Error:
      self.failed = true;
      break;
    case Field::None:
    case Field::Choices:
    case Field::Delta:
      break;
  }
}

void AiStreamDecoder::onPrefix(void* context, const char*, size_t) {
  static_cast<AiStreamDecoder*>(context)->failed = true;
}

void AiStreamDecoder::onScalar(void* context) {
  auto& self = *static_cast<AiStreamDecoder*>(context);
  if (self.field == Field::Error)
    self.failed = true;
  else if (self.field == Field::Type)
    self.failed = true;
  self.field = Field::None;
}

void AiStreamDecoder::onNumber(void* context, const char*, size_t) {
  static_cast<AiStreamDecoder*>(context)->onScalar(context);
}
void AiStreamDecoder::onBool(void* context, bool) { static_cast<AiStreamDecoder*>(context)->onScalar(context); }
void AiStreamDecoder::onNull(void* context) { static_cast<AiStreamDecoder*>(context)->onScalar(context); }

void AiStreamDecoder::onObjectStart(void* context) {
  auto& self = *static_cast<AiStreamDecoder*>(context);
  const Field field = self.field;
  self.field = Field::None;
  if (field == Field::Error) {
    self.failed = true;
    return;
  }
  if (self.depth == 0) {
    self.startContainer(Role::Root);
    return;
  }
  if (field == Field::Delta) {
    self.startContainer(Role::Delta);
  } else if (self.role() == Role::Choices) {
    // choices[0] is the answer this decoder reports; later choices are ignored.
    self.choiceIndex = self.elements[self.depth - 1];
    self.startContainer(Role::Choice);
  } else {
    self.startContainer(Role::Other);
  }
}

void AiStreamDecoder::closeContainer() {
  if (depth == 0) {
    failed = true;
    return;
  }
  --depth;
  field = Field::None;
  if (depth > 0) {
    const Role parent = stack[depth - 1];
    if ((parent == Role::Choices || parent == Role::List) && elements[depth - 1] < 0xFF) ++elements[depth - 1];
  }
}

void AiStreamDecoder::onObjectEnd(void* context) { static_cast<AiStreamDecoder*>(context)->closeContainer(); }

void AiStreamDecoder::onArrayStart(void* context) {
  auto& self = *static_cast<AiStreamDecoder*>(context);
  const Field field = self.field;
  self.field = Field::None;
  if (field == Field::Error) {
    self.failed = true;
    return;
  }
  self.startContainer(field == Field::Choices ? Role::Choices : Role::Other);
}

void AiStreamDecoder::onArrayEnd(void* context) { static_cast<AiStreamDecoder*>(context)->closeContainer(); }
