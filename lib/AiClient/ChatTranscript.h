#pragma once

#include <cstddef>
#include <string>
#include <vector>

// One chat per book, kept as JSON next to that book's other caches. The format
// is versioned so a future field can be added without misreading old files, and
// bounded in both message count and bytes: this lives on an SD card read by a
// device with no room for an unbounded transcript.
namespace aichat {

constexpr uint32_t VERSION = 1;
constexpr size_t MAX_MESSAGES = 24;
constexpr size_t MAX_MESSAGE_BYTES = 8192;
constexpr size_t MAX_TOTAL_BYTES = 24576;
constexpr size_t MAX_FILE_BYTES = 65536;

struct Message {
  bool fromUser = false;
  std::string text;
};

// Drops the oldest turns until the transcript fits both limits, then trims the
// last message to the per-message cap. Keeps user/assistant pairs aligned by
// dropping one message at a time.
void trim(std::vector<Message>& messages);

// Returns an empty string when the transcript cannot be written.
std::string serialize(const std::vector<Message>& messages);

// False when the document is missing, malformed, or from another version.
// The parser drops messages that exceed the per-message cap rather than failing.
bool parse(const char* json, size_t length, std::vector<Message>& messages);

}  // namespace aichat
