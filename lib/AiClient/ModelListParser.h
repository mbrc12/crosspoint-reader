#pragma once

#include <StreamingJsonParser.h>

#include <cstddef>
#include <cstdint>

#include "JsonStreamValidator.h"

// Callbacks can run before the document ends. Discard results if complete() is false.
// Only language models are reported: catalogues that label entries as chat,
// decision or embedding keep their non-chat entries out of the list.
// IDs and labels are borrowed only for the duration of the callback.
class ModelListParser {
 public:
  enum class Format : uint8_t { OpenAiCompatible, ChatGpt };
  using ModelCallback = bool (*)(void* context, const char* id, const char* label);
  static constexpr size_t MAX_FIELD_BYTES = 128;

  ModelListParser(Format format, ModelCallback callback, void* context);
  bool feed(const char* data, size_t length);
  bool complete() const;

 private:
  enum class Field : uint8_t { None, List, Id, Label, Visibility, Kind };
  static void onKey(void* context, const char* value, size_t length);
  static void onString(void* context, const char* value, size_t length);
  static void onStringPrefix(void* context, const char* value, size_t length);
  static void onNumber(void* context, const char* value, size_t length);
  static void onBool(void* context, bool value);
  static void onNull(void* context);
  static void onObjectStart(void* context);
  static void onObjectEnd(void* context);
  static void onArrayStart(void* context);
  static void onArrayEnd(void* context);

  Format format;
  ModelCallback callback;
  void* context;
  JsonCallbacks callbacks;
  StreamingJsonParser parser;
  JsonStreamValidator validator;
  char id[MAX_FIELD_BYTES + 1] = {};
  char label[MAX_FIELD_BYTES + 1] = {};
  char visibility[16] = {};
  char kind[16] = {};
  uint8_t depth = 0;
  Field field = Field::None;
  bool rootSeen = false;
  bool rootClosed = false;
  bool listSeen = false;
  bool listOpen = false;
  bool inModel = false;
  bool fieldTooLong = false;
  bool failed = false;
};
