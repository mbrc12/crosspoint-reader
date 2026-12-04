#pragma once

#include <cstddef>
#include <cstdint>

// The prompt tests only exercise message building; overrides need no storage.
class HalFile {
 public:
  HalFile() = default;
  size_t size() { return 0; }
  int read(void*, size_t) { return 0; }
  void close() {}
  explicit operator bool() const { return false; }
};

class HalStorage {
 public:
  bool openFileForRead(const char*, const char*, HalFile&) { return false; }
};
inline HalStorage Storage;
