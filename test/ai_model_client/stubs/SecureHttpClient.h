#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace fake {
extern std::string url;
extern std::map<std::string, std::string> headers;
extern std::string body;
extern std::string requestBody;
extern std::vector<std::string> responses;
extern std::vector<std::string> requests;
extern std::vector<int> statuses;
extern int status;
extern bool verified;
extern bool connected;
extern bool complete;
void reset();
}  // namespace fake
namespace freeink {
class SecureHttpClient {
 public:
  void setCACert(const char*) { fake::verified = true; }
  void setTimeout(uint32_t) {}
  void setUserAgent(const std::string&) {}
  bool begin(const std::string& value) {
    fake::url = value;
    return true;
  }
  bool connect(const std::function<bool()>& abort) { return fake::connected && !abort(); }
  void addHeader(const std::string& name, const std::string& value) { fake::headers[name] = value; }
  int GET(const std::function<bool(const uint8_t*, size_t)>& callback, const std::function<bool()>& abort) {
    if (!abort() && fake::status == 200 &&
        !callback(reinterpret_cast<const uint8_t*>(fake::body.data()), fake::body.size()))
      fake::complete = false;
    return fake::status;
  }
  int sendRequest(const char*, const uint8_t* payload, size_t length,
                  const std::function<bool(const uint8_t*, size_t)>& callback, const std::function<bool()>& abort) {
    fake::requestBody.assign(reinterpret_cast<const char*>(payload), length);
    fake::requests.push_back(fake::requestBody);
    if (!fake::statuses.empty()) {
      fake::status = fake::statuses.front();
      fake::statuses.erase(fake::statuses.begin());
    }
    if (!fake::responses.empty()) {
      fake::body = fake::responses.front();
      fake::responses.erase(fake::responses.begin());
    }
    return GET(callback, abort);
  }
  void end() {}
  int getStatus() const { return fake::status; }
  bool responseComplete() const { return fake::complete; }
};
}  // namespace freeink
