// Downloads a web address to PSRAM. Used for covers and for the music server.
#pragma once

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>

static const size_t kMaxFile = 2 * 1024 * 1024;

/// Catches an HTTP answer in PSRAM (also works with chunked answers).
class MemorySink : public Stream {
 public:
  uint8_t* data = nullptr;
  size_t length = 0;
  bool overflow = false;

  ~MemorySink() { heap_caps_free(data); }
  /// Hands over the block; the caller has to release it.
  uint8_t* release() {
    uint8_t* d = data;
    data = nullptr;
    length = _capacity = 0;
    return d;
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* src, size_t n) override {
    if (length + n > _capacity) {
      size_t want = _capacity == 0 ? 96 * 1024 : _capacity * 2;
      while (want < length + n) want *= 2;
      if (want > kMaxFile) {
        overflow = true;
        return 0;
      }
      uint8_t* bigger = (uint8_t*)heap_caps_realloc(data, want, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (bigger == nullptr) {
        overflow = true;
        return 0;
      }
      data = bigger;
      _capacity = want;
    }
    memcpy(data + length, src, n);
    length += n;
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

 private:
  size_t _capacity = 0;
};

/// Returns the HTTP status, or a negative number without an answer. With json it
/// becomes a POST, or the method you give. A token goes along as Bearer.
inline int fetchUrl(const String& url, MemorySink& sink, int timeoutMs, const String& json = String(),
                    const char* method = "POST", const String& token = String()) {
  HTTPClient http;
  WiFiClient plain;
  WiFiClientSecure secure;
  bool https = url.startsWith("https://");
  if (https) secure.setInsecure();  // only public pictures; do not store certificates
  http.setConnectTimeout(3000);
  http.setTimeout(timeoutMs);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!(https ? http.begin(secure, url) : http.begin(plain, url))) return -1;
  if (token.length() > 0) http.addHeader("Authorization", "Bearer " + token);
  int code;
  if (json.length() > 0) {
    http.addHeader("Content-Type", "application/json");
    code = http.sendRequest(method, json);
  } else {
    code = http.GET();
  }
  if (code == HTTP_CODE_OK) http.writeToStream(&sink);
  http.end();
  return code;
}
