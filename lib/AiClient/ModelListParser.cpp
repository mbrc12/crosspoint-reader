#include "ModelListParser.h"

#include <cstring>

namespace {
bool equals(const char* value, const size_t length, const char* expected) {
  return strlen(expected) == length && memcmp(value, expected, length) == 0;
}

bool copyField(char* destination, const size_t capacity, const char* value, const size_t length) {
  if (length >= capacity || memchr(value, '\0', length) != nullptr) return false;
  memcpy(destination, value, length);
  destination[length] = '\0';
  return true;
}
// The list is for language models. Catalogues label some entries with a kind
// ("chat", "decision", "embedding") and others carry none, so a labeled
// non-chat entry is dropped and an unlabeled one is judged by its id.
bool isLanguageModel(const char* id, const char* kind) {
  if (kind[0] != '\0') return strcmp(kind, "chat") == 0 || strcmp(kind, "model") == 0;
  static constexpr const char* NON_CHAT[] = {"embedding",  "whisper", "tts-",      "dall-e",
                                             "moderation", "rerank",  "-decision", "guard"};
  for (const char* marker : NON_CHAT) {
    if (strstr(id, marker) != nullptr) return false;
  }
  return true;
}
}  // namespace

ModelListParser::ModelListParser(const Format format, const ModelCallback callback, void* const context)
    : format(format),
      callback(callback),
      context(context),
      callbacks{this,          onKey,       onString,     onNumber,   onBool,        onNull,
                onObjectStart, onObjectEnd, onArrayStart, onArrayEnd, onStringPrefix},
      parser(callbacks) {}

bool ModelListParser::feed(const char* data, const size_t length) {
  if (failed || parser.hasError()) return false;
  for (size_t i = 0; i < length; ++i) {
    if (!validator.feed(data[i])) {
      failed = true;
      return false;
    }
    if (rootClosed) {
      if (data[i] != ' ' && data[i] != '\n' && data[i] != '\r' && data[i] != '\t') failed = true;
    } else {
      parser.feed(data + i, 1);
    }
    if (failed || parser.hasError()) return false;
  }
  return true;
}

bool ModelListParser::complete() const {
  return !failed && !parser.hasError() && validator.complete() && rootSeen && rootClosed && listSeen && !listOpen &&
         depth == 0;
}

void ModelListParser::onKey(void* context, const char* value, const size_t length) {
  auto& self = *static_cast<ModelListParser*>(context);
  self.field = Field::None;
  if (self.depth == 1 && equals(value, length, self.format == Format::ChatGpt ? "models" : "data")) {
    self.field = Field::List;
  } else if (self.inModel && self.depth == 3) {
    if (equals(value, length, self.format == Format::ChatGpt ? "slug" : "id")) {
      self.field = Field::Id;
    } else if (equals(value, length, "display_name") || equals(value, length, "name")) {
      self.field = Field::Label;
    } else if (self.format == Format::ChatGpt && equals(value, length, "visibility")) {
      self.field = Field::Visibility;
    } else if (equals(value, length, "type")) {
      self.field = Field::Kind;
    }
  }
}

void ModelListParser::onString(void* context, const char* value, const size_t length) {
  auto& self = *static_cast<ModelListParser*>(context);
  if (!self.inModel || self.depth != 3) return;
  switch (self.field) {
    case Field::Id:
      self.fieldTooLong |= !copyField(self.id, sizeof(self.id), value, length);
      break;
    case Field::Label:
      self.fieldTooLong |= !copyField(self.label, sizeof(self.label), value, length);
      break;
    case Field::Visibility:
      self.fieldTooLong |= !copyField(self.visibility, sizeof(self.visibility), value, length);
      break;
    case Field::Kind:
      self.fieldTooLong |= !copyField(self.kind, sizeof(self.kind), value, length);
      break;
    case Field::None:
    case Field::List:
      break;
  }
  self.field = Field::None;
}

void ModelListParser::onStringPrefix(void* context, const char*, size_t) {
  static_cast<ModelListParser*>(context)->failed = true;
}

void ModelListParser::onNumber(void* context, const char*, size_t) {
  static_cast<ModelListParser*>(context)->field = Field::None;
}

void ModelListParser::onBool(void* context, bool) { static_cast<ModelListParser*>(context)->field = Field::None; }

void ModelListParser::onNull(void* context) { static_cast<ModelListParser*>(context)->field = Field::None; }

void ModelListParser::onObjectStart(void* context) {
  auto& self = *static_cast<ModelListParser*>(context);
  if (self.depth == 0) {
    if (self.rootSeen) self.failed = true;
    self.rootSeen = true;
  } else if (self.depth == 2 && self.listOpen) {
    self.inModel = true;
    self.id[0] = self.label[0] = self.visibility[0] = self.kind[0] = '\0';
    self.fieldTooLong = false;
  }
  ++self.depth;
  self.field = Field::None;
}

void ModelListParser::onObjectEnd(void* context) {
  auto& self = *static_cast<ModelListParser*>(context);
  if (self.depth == 0) {
    self.failed = true;
    return;
  }
  if (self.inModel && self.depth == 3) {
    const bool visible = self.format != Format::ChatGpt || strcmp(self.visibility, "list") == 0;
    if (!self.fieldTooLong && self.id[0] && visible && isLanguageModel(self.id, self.kind) && self.callback &&
        !self.callback(self.context, self.id, self.label[0] ? self.label : self.id)) {
      self.failed = true;
    }
    self.inModel = false;
  }
  if (--self.depth == 0) self.rootClosed = true;
  self.field = Field::None;
}

void ModelListParser::onArrayStart(void* context) {
  auto& self = *static_cast<ModelListParser*>(context);
  if (self.depth == 1 && self.field == Field::List) {
    if (self.listSeen) self.failed = true;
    self.listSeen = true;
    self.listOpen = true;
  }
  ++self.depth;
  self.field = Field::None;
}

void ModelListParser::onArrayEnd(void* context) {
  auto& self = *static_cast<ModelListParser*>(context);
  if (self.depth == 0) {
    self.failed = true;
    return;
  }
  if (self.depth == 2 && self.listOpen) self.listOpen = false;
  --self.depth;
  self.field = Field::None;
}
