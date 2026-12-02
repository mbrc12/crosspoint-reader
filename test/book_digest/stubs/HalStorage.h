#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

// In-memory stand-in for the SD-backed handle: the digest code only needs
// seek/position/read/write, so a vector with a cursor is enough.
class HalFile {
 public:
  std::vector<uint8_t> data;
  size_t pos = 0;

  bool seek(size_t position) {
    pos = position;
    return true;
  }
  size_t position() const { return pos; }
  // The digest validates its header against the real file lengths.
  size_t fileSize() { return data.size(); }
  uint64_t fileSize64() { return data.size(); }
  int read(void* buffer, size_t count) {
    const size_t available = pos < data.size() ? data.size() - pos : 0;
    const size_t n = std::min(count, available);
    if (n > 0) std::memcpy(buffer, data.data() + pos, n);
    pos += n;
    return static_cast<int>(n);
  }
  size_t write(const uint8_t* buffer, size_t count) {
    if (pos + count > data.size()) data.resize(pos + count, 0);
    std::memcpy(data.data() + pos, buffer, count);
    pos += count;
    return count;
  }
  void flush() {}
};
