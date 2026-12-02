#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// Protocol tests only build request bodies and headers, so the transport is
// reduced to the interface the protocol table mentions.
namespace freeink {
class SecureHttpClient {
 public:
  void addHeader(const std::string& name, const std::string& value) { headers.emplace_back(name, value); }
  std::vector<std::pair<std::string, std::string>> headers;
};
}  // namespace freeink
