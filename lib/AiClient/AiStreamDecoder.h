#pragma once

#include <StreamingJsonParser.h>

#include <cstddef>
#include <cstdint>

#include "JsonStreamValidator.h"

// Incremental server-sent event decoder for OpenAI Chat Completions and the
// Anthropic Messages API. Text is emitted only for a fully validated event, so
// a malformed or out-of-order event can never contribute output. Callback
// bytes are borrowed and valid only for the call.
class AiStreamDecoder {
 public:
  enum class Format : uint8_t { OpenAi, Anthropic };
  using DeltaCallback = bool (*)(void* context, const char* text, size_t length);
  // Receives each fully validated event payload (the JSON after "data:"), which
  // is how tool calls reach AiToolCalls without teaching this decoder every
  // provider's tool-call shape.
  using EventCallback = bool (*)(void* context, const char* json, size_t length);
  static constexpr size_t MAX_LINE = 4096;
  static constexpr size_t MAX_EVENT = 4096;
  static constexpr size_t MAX_DELTA = 2047;
  static constexpr uint8_t MAX_DEPTH = 12;

  AiStreamDecoder(Format format, DeltaCallback callback, void* context, EventCallback onEvent = nullptr);
  bool feed(const char* data, size_t length);
  bool complete() const;
  bool cancelled() const { return callbackStopped; }

 private:
  // Container roles on the path to an emitted string; Other never emits.
  enum class Role : uint8_t { None, Root, Choices, Choice, Delta, List, Error, Other };
  enum class Field : uint8_t { None, Choices, Delta, Content, Text, Type, Error };

  static void onKey(void* context, const char* text, size_t length);
  static void onString(void* context, const char* text, size_t length);
  static void onPrefix(void* context, const char* text, size_t length);
  static void onObjectStart(void* context);
  static void onObjectEnd(void* context);
  static void onArrayStart(void* context);
  static void onArrayEnd(void* context);
  static void onNumber(void* context, const char* text, size_t length);
  static void onBool(void* context, bool value);
  static void onNull(void* context);

  bool endLine();
  void appendData(const char* text, size_t length);
  bool dispatch();
  void resetEvent();
  void startContainer(Role role);
  void closeContainer();
  void onScalar(void* context);
  bool emit(const char* text, size_t length);
  Role role() const { return depth ? stack[depth - 1] : Role::None; }

  Format format;
  DeltaCallback callback;
  EventCallback onEvent;
  void* context;
  JsonCallbacks callbacks;
  StreamingJsonParser parser;
  JsonStreamValidator validator;
  char line[MAX_LINE + 1] = {};
  char event[MAX_EVENT + 1] = {};
  char type[32] = {};
  char deltaType[24] = {};
  Role stack[MAX_DEPTH] = {};
  uint8_t elements[MAX_DEPTH] = {};
  Field field = Field::None;
  size_t lineLength = 0;
  size_t eventLength = 0;
  uint32_t choiceIndex = 0;
  uint8_t depth = 0;
  bool dataSeen = false;
  bool lastWasCr = false;
  bool done = false;
  bool failed = false;
  bool started = false;
  bool callbackStopped = false;
};
