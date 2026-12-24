#include "tuya_cloud.h"

#include <mbedtls/base64.h>

#include <memory>

#include "fetch.h"
#include "json.h"
#include "lang.h"
#include "tuya_crypt.h"

namespace tuya {

// This is how Home Assistant signs in; Tuya allows it without a developer account.
static const char* const kClient = "HA_3y9q4ak7g4ephrvke";
static const char* const kSchema = "haauthorize";
static const char* const kLogin = "https://apigw.iotbing.com/v1.0/m/life/home-assistant/qrcode/tokens";
static const int kTimeoutMs = 10000;

/// A connection that stays open between questions; opening a new one takes long every time.
class Line {
 public:
  Line() {
    _secure.useBuiltinCACertBundle();  // keys pass here: the server has to be the real one
    _http.setConnectTimeout(kTimeoutMs);
    _http.setTimeout(kTimeoutMs);
    _http.setReuse(true);
  }
  ~Line() { _secure.stop(); }

  bool ask(const char* method, const String& url, const std::vector<std::pair<const char*, String>>& headers,
           MemorySink& sink) {
    if (!_http.begin(_secure, url)) return fail("address", 0);
    for (auto& h : headers) _http.addHeader(h.first, h.second);
    if (strcmp(method, "POST") == 0) _http.addHeader("Content-Length", "0");
    int code = _http.sendRequest(method, String());
    if (code == HTTP_CODE_OK) _http.writeToStream(&sink);
    if (code < 0) {
      char words[2];
      int tls = _secure.lastError(words, sizeof(words));
      _http.end();
      return tls < 0 ? fail("security", tls) : fail("connection", code);
    }
    _http.end();
    if (code != HTTP_CODE_OK) return fail("answer", code);
    if (sink.length == 0 || sink.overflow) return fail("empty answer", 0);
    return sink.write((uint8_t)0) == 1;  // terminator for the JSON reader
  }

  String error;  // what went wrong

 private:
  bool fail(const char* what, int code) {
    error = String(tr("error")) + " " + tr(what) + " " + String(code) + ", " +
            String((int)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024)) + " kB";
    return false;
  }

  WiFiClientSecure _secure;
  HTTPClient _http;
};

static Json reader(MemorySink& sink) { return Json((char*)sink.data, (char*)sink.data + sink.length - 1); }

static String urlEncode(const String& s) {
  String out;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') {
      out += c;
    } else {
      uint8_t b = c;
      out += "%" + toHex(&b, 1);
    }
  }
  return out;
}

/// Reads a large number; atoi overflows on milliseconds.
static int64_t longNumber(Json& in) {
  in.space();
  int64_t v = strtoll(in.p, nullptr, 10);
  in.skip();
  return v;
}

/// Takes over a text; skips anything else.
static void text(Json& in, String& out) {
  in.space();
  const char* s = *in.p == '"' ? in.string() : nullptr;
  if (s != nullptr) out = s;
  else in.skip();
}

// ---------------------------------------------------------------------------
// Signing in
// ---------------------------------------------------------------------------

Login::Answer Login::start(const String& userCode) {
  _user = userCode;
  _user.trim();
  Line line;
  MemorySink sink;
  String url = String(kLogin) + "?clientid=" + kClient + "&usercode=" + urlEncode(_user) + "&schema=" + kSchema;
  if (!line.ask("POST", url, {}, sink)) {
    _error = line.error;
    return Answer::None;
  }
  Json in = reader(sink);
  if (!in.take('{')) return Answer::None;
  const char* key;
  bool first = true, success = false;
  while (in.key(key, first)) {
    if (strcmp(key, "success") == 0) {
      success = in.boolean();
    } else if (strcmp(key, "result") == 0 && in.take('{')) {
      bool firstField = true;
      while (in.key(key, firstField)) {
        if (strcmp(key, "qrcode") == 0) text(in, _qr);
        else in.skip();
      }
    } else {
      in.skip();
    }
  }
  return success && _qr.length() > 0 ? Answer::Ok : Answer::Refused;
}

bool Login::confirmed() {
  Line line;
  MemorySink sink;
  String url = String(kLogin) + "/" + urlEncode(_qr) + "?clientid=" + kClient + "&usercode=" + urlEncode(_user);
  if (!line.ask("GET", url, {}, sink)) return false;
  Json in = reader(sink);
  if (!in.take('{')) return false;
  const char* key;
  bool first = true, success = false;
  while (in.key(key, first)) {
    if (strcmp(key, "success") == 0) {
      success = in.boolean();
    } else if (strcmp(key, "t") == 0) {
      _time = longNumber(in);
      _timeAt = millis();
    } else if (strcmp(key, "result") == 0 && in.take('{')) {
      bool firstField = true;
      while (in.key(key, firstField)) {
        if (strcmp(key, "access_token") == 0) text(in, _access);
        else if (strcmp(key, "refresh_token") == 0) text(in, _refresh);
        else if (strcmp(key, "endpoint") == 0) text(in, _endpoint);
        else in.skip();
      }
    } else {
      in.skip();
    }
  }
  return success && _access.length() > 0 && _endpoint.startsWith("https://");
}

// ---------------------------------------------------------------------------
// Questions to the server, signed and encrypted
// ---------------------------------------------------------------------------

/// An answer of the server, decrypted in PSRAM.
class Answered {
 public:
  ~Answered() { heap_caps_free(_block); }

  /// Decrypts base64 of iv, contents and tag.
  bool open(const char* base64, const String& secret) {
    size_t n = strlen(base64), room = n * 3 / 4 + 4;
    // Everything aligned to 64 bytes: then the encryption hardware can reach it directly.
    size_t half = (room + 191) & ~(size_t)63;
    _block = (uint8_t*)heap_caps_malloc(half * 2 + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (_block == nullptr) return false;
    uint8_t* aligned = (uint8_t*)(((uintptr_t)_block + 63) & ~(uintptr_t)63);
    uint8_t* sealed = aligned + 64 - kIv;
    _plain = aligned + half;
    size_t got = 0;
    if (mbedtls_base64_decode(sealed, room, &got, (const uint8_t*)base64, n) != 0 || got < kIv + kTag) return false;
    _size = got - kIv - kTag;
    if (!gcmOpen((const uint8_t*)secret.c_str(), sealed, nullptr, 0, sealed + kIv, got - kIv, _plain)) return false;
    _plain[_size] = 0;
    return true;
  }
  Json reader() { return Json((char*)_plain, (char*)_plain + _size); }

 private:
  uint8_t* _block = nullptr;
  uint8_t* _plain = nullptr;
  size_t _size = 0;
};

static String base64(const Bytes& in) {
  Bytes out(in.size() * 4 / 3 + 5);
  size_t n = 0;
  if (mbedtls_base64_encode(out.data(), out.size(), &n, in.data(), in.size()) != 0) return String();
  return String((const char*)out.data());
}

static String hmacHex(const String& key, const String& message) {
  uint8_t sum[kHash];
  hmacSha256((const uint8_t*)key.c_str(), key.length(), (const uint8_t*)message.c_str(), message.length(), sum);
  return toHex(sum, kHash);
}

static String uuid() {
  uint8_t r[16];
  randomBytes(r, sizeof(r));
  r[6] = (r[6] & 0x0F) | 0x40;
  r[8] = (r[8] & 0x3F) | 0x80;
  String h = toHex(r, sizeof(r));
  return h.substring(0, 8) + "-" + h.substring(8, 12) + "-" + h.substring(12, 16) + "-" + h.substring(16, 20) + "-" +
         h.substring(20);
}

/// Encrypts the parameters of a question.
static String sealQuery(const String& json, const String& secret) {
  static const char kLetters[] = "ABCDEFGHJKMNPQRSTWXYZabcdefhijkmnprstwxyz2345678";
  Bytes iv(kIv);
  randomBytes(iv.data(), iv.size());
  for (uint8_t& b : iv) b = kLetters[b % (sizeof(kLetters) - 1)];
  Bytes sealed(json.length() + kTag);
  if (!gcmSeal((const uint8_t*)secret.c_str(), iv.data(), nullptr, 0, (const uint8_t*)json.c_str(), json.length(),
               sealed.data())) {
    return String();
  }
  return base64(iv) + base64(sealed);
}

/// What every question needs.
struct Session {
  Line line;
  String endpoint, access, refresh;
  int64_t time;
  uint32_t timeAt;

  bool ask(const String& path, const String& query, Answered& answer) {
    String id = uuid();
    String seed = id + refresh;
    uint8_t digest[kBlock];
    md5((const uint8_t*)seed.c_str(), seed.length(), digest);
    String hash = toHex(digest, kBlock);
    String secret = hmacHex(id, hash).substring(0, 16);
    String sealed = query.length() > 0 ? sealQuery(query, secret) : String();
    char when[24];
    snprintf(when, sizeof(when), "%lld", (long long)(time + (uint32_t)(millis() - timeAt)));
    String sign = hmacHex(hash, String("X-appKey=") + kClient + "||X-requestId=" + id + "||X-time=" + when +
                                    "||X-token=" + access + sealed);
    String url = endpoint + path;
    if (sealed.length() > 0) url += "?encdata=" + urlEncode(sealed);
    MemorySink sink;
    if (!line.ask("GET", url,
                  {{"X-appKey", kClient}, {"X-requestId", id}, {"X-sid", ""}, {"X-time", when}, {"X-token", access},
                   {"X-sign", sign}},
                  sink)) {
      return false;
    }
    Json in = tuya::reader(sink);
    if (!in.take('{')) return false;
    const char* key;
    bool first = true, success = false;
    const char* result = nullptr;
    while (in.key(key, first)) {
      if (strcmp(key, "success") == 0) success = in.boolean();
      else if (strcmp(key, "result") != 0 || (result = in.string()) == nullptr) in.skip();
    }
    return success && result != nullptr && answer.open(result, secret);
  }
};

// ---------------------------------------------------------------------------
// Devices
// ---------------------------------------------------------------------------

/// A data point as the server describes it.
struct Point {
  int dp = 0;
  String raw, code;  // name on the device and the standard name
  int min = 0, max = 0;
  int saturation = 0;       // highest saturation, for a color
  std::vector<std::pair<String, String>> words;  // word on the device and the standard word
};

/// Reads min and max, and for a color the largest saturation.
static void readRange(Json in, Point& p) {
  if (!in.take('{')) return;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    if (strcmp(key, "min") == 0) {
      p.min = in.number();
    } else if (strcmp(key, "max") == 0) {
      p.max = in.number();
    } else if (strcmp(key, "s") == 0) {
      Point s;
      in.space();
      char* from = in.p;
      in.skip();
      readRange(Json(from, in.p), s);
      p.saturation = s.max;
    } else {
      in.skip();
    }
  }
}

/// Reads {"FZ":{"value":"close"}}.
static void readWords(Json& in, Point& p) {
  if (!in.take('{')) return in.skip();
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    String word = key, value;
    if (!in.take('{')) {
      in.skip();
      continue;
    }
    bool firstField = true;
    while (in.key(key, firstField)) {
      if (strcmp(key, "value") == 0) text(in, value);
      else in.skip();
    }
    if (value.length() > 0) p.words.push_back({word, value});
  }
}

static bool readPoints(Json in, std::vector<Point>& points) {
  if (!in.take('{')) return false;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    if (strcmp(key, "dpStatusRelationDTOS") != 0 || !in.take('[')) {
      in.skip();
      continue;
    }
    while (in.take('{')) {
      Point p;
      bool firstField = true;
      while (in.key(key, firstField)) {
        if (strcmp(key, "dpId") == 0) {
          p.dp = in.number();
        } else if (strcmp(key, "dpCode") == 0) {
          text(in, p.raw);
        } else if (strcmp(key, "statusCode") == 0) {
          text(in, p.code);
        } else if (strcmp(key, "enumMappingMap") == 0) {
          readWords(in, p);
        } else if (strcmp(key, "valueDesc") == 0) {
          // Sometimes an object, sometimes the same as text.
          in.space();
          if (*in.p == '"') {
            char* s = in.string();
            if (s != nullptr) readRange(Json(s, s + strlen(s)), p);
          } else {
            char* from = in.p;
            in.skip();
            readRange(Json(from, in.p), p);
          }
        } else {
          in.skip();
        }
      }
      if (p.code.length() == 0) p.code = p.raw;
      points.push_back(p);
      in.take(',');
    }
    in.take(']');
  }
  return true;
}

/// "switch", "switch_1" and so on; not "switch_inching".
static bool isSwitch(const String& code) {
  if (code == "switch") return true;
  if (!code.startsWith("switch_") || code.length() < 8) return false;
  for (size_t i = 7; i < code.length(); i++) {
    if (!isdigit((unsigned char)code[i])) return false;
  }
  return true;
}

/// "control", or "control_2" for a double switch.
static bool isCover(const String& code) {
  return code == "control" || (code.startsWith("control_") && code.length() == 9 && isdigit((unsigned char)code[8]));
}

static std::vector<Part> makeParts(const std::vector<Point>& points) {
  std::vector<Part> parts;
  Part light;
  light.kind = Part::Kind::Light;
  for (const Point& p : points) {
    Part part;
    part.dp = p.dp;
    if (p.code == "switch_led") {
      light.dp = p.dp;
    } else if (p.code == "work_mode") {
      light.mode = p.dp;
    } else if (p.code == "bright_value" || p.code == "bright_value_v2") {
      light.bright = p.dp;
      bool wide = p.code.endsWith("_v2");
      light.brightMin = p.max > 0 ? p.min : wide ? 10 : 25;
      light.brightMax = p.max > 0 ? p.max : wide ? 1000 : 255;
    } else if (p.code == "colour_data" || p.code == "colour_data_v2") {
      light.colour = p.dp;
      light.shortColour = p.saturation > 0 ? p.saturation > 255 : p.code.endsWith("_v2");
    } else if (isSwitch(p.code)) {
      parts.push_back(part);
    } else if (isCover(p.code)) {
      part.kind = Part::Kind::Cover;
      static const char* const kStandard[3] = {"open", "stop", "close"};
      for (int i = 0; i < 3; i++) {
        part.words[i] = kStandard[i];
        for (auto& w : p.words) {
          if (w.second == kStandard[i]) part.words[i] = w.first;
        }
      }
      parts.push_back(part);
    }
  }
  if (light.dp != 0) parts.insert(parts.begin(), light);
  return parts;
}

/// Reads the numbers of all homes.
static bool readHomes(Json in, std::vector<String>& homes) {
  if (!in.take('[')) return false;
  while (in.take('{')) {
    const char* key;
    bool first = true;
    while (in.key(key, first)) {
      if (strcmp(key, "ownerId") != 0) {
        in.skip();
        continue;
      }
      in.space();
      String id;
      if (*in.p == '"') {
        text(in, id);
      } else {
        const char* from = in.p;
        in.skip();
        while (from < in.p) id += *from++;
        id.trim();
      }
      if (id.length() > 0) homes.push_back(id);
    }
    in.take(',');
  }
  return true;
}

static bool readDevices(Json in, std::vector<Found>& found, int& viaHub) {
  if (!in.take('[')) return false;
  while (in.take('{')) {
    Found d;
    bool sub = false, first = true;
    const char* key;
    while (in.key(key, first)) {
      if (strcmp(key, "id") == 0) text(in, d.id);
      else if (strcmp(key, "name") == 0) text(in, d.name);
      else if (strcmp(key, "local_key") == 0) text(in, d.key);
      else if (strcmp(key, "sub") == 0) sub = in.boolean();
      else in.skip();
    }
    in.take(',');
    bool known = false;
    for (const Found& f : found) known = known || f.id == d.id;
    if (d.id.length() == 0 || known) continue;
    if (sub) viaHub++;
    else if (d.key.length() == kBlock) found.push_back(d);
  }
  return true;
}

bool Login::devices(std::vector<Found>& found, int& viaHub, const std::function<bool(int, int)>& progress) {
  std::unique_ptr<Session> s(new Session());
  s->endpoint = _endpoint;
  s->access = _access;
  s->refresh = _refresh;
  s->time = _time;
  s->timeAt = _timeAt;
  auto lost = [&](const char* step) {
    _error = String(tr(step)) + (s->line.error.length() > 0 ? ": " + s->line.error : String(": ") + tr("unexpected answer"));
    return false;
  };
  std::vector<String> homes;
  {
    Answered a;
    if (!s->ask("/v1.0/m/life/users/homes", "", a) || !readHomes(a.reader(), homes)) return lost("homes");
  }
  viaHub = 0;
  for (const String& home : homes) {
    Answered a;
    if (!s->ask("/v1.0/m/life/ha/home/devices", "{\"homeId\":\"" + home + "\"}", a)) return lost("list");
    if (!readDevices(a.reader(), found, viaHub)) return lost("list");
  }
  for (size_t i = 0; i < found.size(); i++) {
    if (!progress(i, found.size())) return false;
    Answered a;
    std::vector<Point> points;
    if (!s->ask("/v1.0/m/life/devices/" + found[i].id + "/status", "", a) || !readPoints(a.reader(), points)) continue;
    found[i].parts = makeParts(points);
  }
  return true;
}

}  // namespace tuya
