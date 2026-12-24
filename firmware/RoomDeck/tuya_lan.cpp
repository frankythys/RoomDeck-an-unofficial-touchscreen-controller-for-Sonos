#include "tuya_lan.h"

#include <mbedtls/base64.h>
#include <time.h>

#include <algorithm>

#include "json.h"
#include "lang.h"
#include "tuya_crypt.h"

namespace tuya {

static const uint16_t kPort = 6668;
static const int kConnectMs = 1200;
static const int kConnectPollMs = 500;  // a reading must not hold up a command for long
static const uint32_t kAnswerMs = 2500;
// Agreeing on a key is fast. When it stays silent, connecting again helps more than waiting.
static const uint32_t kBeginMs = 1000;
static const uint32_t kBeginCalmMs = 400;  // this long we never break off agreeing on a key
static const size_t kMaxFrame = 8 * 1024;

static const uint32_t kPrefix = 0x000055AA, kSuffix = 0x0000AA55;
static const uint32_t kPrefixGcm = 0x00006699, kSuffixGcm = 0x00009966;  // protocol 3.5
static const size_t kHead = 16, kHeadGcm = 18;
static const size_t kVersionHead = 15;  // "3.3" and twelve zeros

enum Command : uint32_t {
  SessionStart = 3,
  SessionAnswer = 4,
  SessionFinish = 5,
  Control = 7,
  Status = 8,
  Query = 10,
  ControlNew = 13,
  QueryNew = 16,
  AskInfo = 37
};

/// A message, without header and checksum and already decrypted as far as the header asks for it.
struct Frame {
  uint32_t command = 0;
  uint32_t code = 0;  // 0 = all right
  Bytes payload;
};

const String* valueOf(const Values& values, int dp) {
  for (const Value& v : values) {
    if (v.dp == dp) return &v.text;
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Bytes
// ---------------------------------------------------------------------------

static void put32(Bytes& out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back((uint8_t)(v >> shift));
}

static uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void append(Bytes& out, const Bytes& more) { out.insert(out.end(), more.begin(), more.end()); }

/// Removes the answer code a device puts before its contents; push messages sometimes have none.
static void takeCode(Frame& f) {
  if (f.payload.size() < 4 || get32(f.payload.data()) > 0xFF) return;
  f.code = get32(f.payload.data());
  f.payload.erase(f.payload.begin(), f.payload.begin() + 4);
}

// ---------------------------------------------------------------------------
// Packing and unpacking messages
// ---------------------------------------------------------------------------

/// Header 55AA, with CRC32 or (from 3.4) HMAC at the end.
static Bytes pack(uint32_t sequence, uint32_t command, const Bytes& payload, const uint8_t* hmacKey) {
  Bytes out;
  put32(out, kPrefix);
  put32(out, sequence);
  put32(out, command);
  put32(out, payload.size() + (hmacKey != nullptr ? kHash : 4) + 4);
  append(out, payload);
  if (hmacKey != nullptr) {
    Bytes sum(kHash);
    hmacSha256(hmacKey, kBlock, out.data(), out.size(), sum.data());
    append(out, sum);
  } else {
    put32(out, crc32(out.data(), out.size()));
  }
  put32(out, kSuffix);
  return out;
}

/// Header 6699: everything with AES-GCM.
static Bytes packGcm(uint32_t sequence, uint32_t command, const Bytes& payload, const uint8_t* key) {
  Bytes out;
  put32(out, kPrefixGcm);
  out.push_back(0);
  out.push_back(0);
  put32(out, sequence);
  put32(out, command);
  put32(out, kIv + payload.size() + kTag);
  Bytes sealed(kIv + payload.size() + kTag);
  randomBytes(sealed.data(), kIv);
  if (!gcmSeal(key, sealed.data(), out.data() + 4, kHeadGcm - 4, payload.data(), payload.size(), sealed.data() + kIv)) {
    return Bytes();
  }
  append(out, sealed);
  put32(out, kSuffixGcm);
  return out;
}

/// Length of the whole message, or 0 when this is not a header.
static size_t frameSize(const uint8_t* head) {
  bool gcm = get32(head) == kPrefixGcm;
  if (!gcm && get32(head) != kPrefix) return 0;
  size_t length = get32(head + (gcm ? 14 : 12));
  if (length > kMaxFrame) return 0;
  return gcm ? kHeadGcm + length + 4 : kHead + length;
}

/// Unpacks a complete message. key is needed for 3.4 (hmac) and 3.5.
static bool unpack(const uint8_t* data, size_t size, const uint8_t* key, bool hmac, Frame& f) {
  if (get32(data) == kPrefixGcm) {
    f.command = get32(data + 10);
    if (size < kHeadGcm + kIv + kTag + 4) return false;
    const uint8_t* iv = data + kHeadGcm;
    size_t sealed = size - kHeadGcm - kIv - 4;
    f.payload.assign(sealed - kTag, 0);
    if (!gcmOpen(key, iv, data + 4, kHeadGcm - 4, iv + kIv, sealed, f.payload.data())) return false;
    takeCode(f);
    return true;
  }
  f.command = get32(data + 8);
  size_t tail = (hmac ? kHash : 4) + 4;
  if (size < kHead + tail) return false;
  size_t checked = size - tail;
  if (hmac) {
    uint8_t sum[kHash];
    hmacSha256(key, kBlock, data, checked, sum);
    if (memcmp(sum, data + checked, kHash) != 0) return false;
  } else if (crc32(data, checked) != get32(data + checked)) {
    return false;
  }
  f.payload.assign(data + kHead, data + checked);
  takeCode(f);
  return true;
}

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------

/// Reads {"1":true,"2":"open"}.
static void readDps(Json& in, Values& values) {
  if (!in.take('{')) return in.skip();
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    Value v;
    v.dp = atoi(key);
    in.space();
    if (*in.p == '"') {
      const char* s = in.string();
      if (s == nullptr) return;
      v.text = s;
    } else {
      const char* from = in.p;
      in.skip();
      while (from < in.p) v.text += *from++;
      v.text.trim();
    }
    values.erase(std::remove_if(values.begin(), values.end(), [&](const Value& o) { return o.dp == v.dp; }), values.end());
    values.push_back(v);
  }
}

/// Looks for "dps", at the top or in "data".
static void readBody(Json& in, Values& values) {
  if (!in.take('{')) return in.skip();
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    if (strcmp(key, "dps") == 0) readDps(in, values);
    else if (strcmp(key, "data") == 0) readBody(in, values);
    else in.skip();
  }
}

static String now() { return String((long)time(nullptr)); }

// ---------------------------------------------------------------------------
// Conversation with a device
// ---------------------------------------------------------------------------

/// A short connection with a device; closes by itself.
class Talk {
 public:
  Talk(const Address& a, String& why, const std::function<bool()>& hurry = nullptr)
      : _a(a), _why(why), _hurry(hurry), _minor(a.version.length() == 3 ? a.version[2] - '0' : 0) {
    memcpy(_key, a.key.c_str(), kBlock);
  }

  bool open() {
    if (_a.host.length() == 0) return fail(tr("not found on your wifi"));
    if (_a.key.length() != kBlock || _minor < 1 || _minor > 5) return fail(tr("unknown protocol"));
    if (!_client.connect(_a.host.c_str(), kPort, _hurry ? kConnectPollMs : kConnectMs)) return fail(tr("refuses the connection"));
    if (_minor < 4 || negotiate()) return true;
    return fail(garbled ? tr("wrong key") : tr("no answer at the start"));
  }

  /// Sets the reason; always returns false.
  bool fail(const String& reason) {
    _why = reason + (_a.version.length() > 0 ? " (" + _a.version + ")" : String());
    return false;
  }
  /// Nothing usable came back to a question or command.
  bool failSilent() { return fail(garbled ? tr("wrong key") : tr("no answer")); }

  bool garbled = false;  // something came back that cannot be read with this key

  bool send(uint32_t command, const String& json) {
    Bytes payload = bytes(json);
    bool bare = command == Query || command == QueryNew;  // questions go without a version header
    if (_minor >= 4) {
      if (!bare) addVersion(payload);
      return sendSession(command, payload);
    }
    if (_minor >= 2) {
      payload = ecbSeal(_key, payload);
      if (!bare) addVersion(payload);
    } else if (command == Control) {
      payload = seal31(payload);
    }
    return write(pack(++_sequence, command, payload, nullptr));
  }

  /// Next message, with readable contents. false when nothing (more) comes.
  bool receive(Frame& f, uint32_t until) {
    if (!read(f, until)) return false;
    Bytes& p = f.payload;
    if (_minor == 4 && !p.empty()) {
      Bytes plain;
      if (!ecbOpen(_key, p.data(), p.size(), plain)) return !(garbled = true);
      p = plain;
    }
    bool versioned = p.size() >= kVersionHead && memcmp(p.data(), "3.", 2) == 0;
    if (_minor == 1) {
      if (versioned) return open31(p);
      return true;
    }
    if (versioned) p.erase(p.begin(), p.begin() + kVersionHead);
    if (_minor < 4 && !p.empty() && p[0] != '{') {
      Bytes plain;
      // An error message in plain text also occurs; we leave that as it is.
      if (ecbOpen(_key, p.data(), p.size(), plain)) p = plain;
      else garbled = true;
    }
    return true;
  }

 private:
  const Address& _a;
  String& _why;
  std::function<bool()> _hurry;  // empty for a command
  int _minor;
  uint8_t _key[kBlock];  // own key, from 3.4 on followed by the one of this conversation
  WiFiClient _client;
  uint32_t _sequence = 0;
  uint32_t _calmUntil = 0;  // no hurry until then

  bool write(const Bytes& data) { return !data.empty() && _client.write(data.data(), data.size()) == data.size(); }

  void addVersion(Bytes& payload) {
    Bytes head = bytes(_a.version);
    head.resize(kVersionHead, 0);
    payload.insert(payload.begin(), head.begin(), head.end());
  }

  bool sendSession(uint32_t command, const Bytes& payload) {
    _sequence++;
    if (_minor == 5) return write(packGcm(_sequence, command, payload, _key));
    return write(pack(_sequence, command, ecbSeal(_key, payload), _key));
  }

  bool fill(uint8_t* out, size_t n, uint32_t until) {
    while (n > 0) {
      int got = _client.available() > 0 ? _client.read(out, n) : 0;
      if (got > 0) {
        out += got;
        n -= got;
        continue;
      }
      if ((_hurry && (int32_t)(millis() - _calmUntil) >= 0 && _hurry()) || !_client.connected() || (int32_t)(millis() - until) >= 0) return false;
      delay(5);
    }
    return true;
  }

  bool read(Frame& f, uint32_t until) {
    f = Frame();
    Bytes data(kHeadGcm);
    if (!fill(data.data(), data.size(), until)) return false;
    size_t size = frameSize(data.data());
    if (size <= kHeadGcm) return false;
    data.resize(size);
    if (!fill(data.data() + kHeadGcm, size - kHeadGcm, until)) return false;
    if (!unpack(data.data(), size, _key, _minor == 4, f)) garbled = true;
    return !garbled;
  }

  /// From 3.4 on both sides first agree on a key for this conversation.
  bool negotiate() {
    Bytes mine(kBlock);
    randomBytes(mine.data(), mine.size());
    // Breaking off a half agreed conversation makes some devices deaf for a while.
    _calmUntil = millis() + kBeginCalmMs;
    if (!sendSession(SessionStart, mine)) return false;
    Frame f;
    uint32_t until = millis() + kBeginMs;
    // A device may report its state first; we skip that.
    while (true) {
      garbled = false;
      bool ok = receive(f, until);
      if (f.command == SessionAnswer) {
        if (!ok) return false;
        break;
      }
      if (!ok && !garbled) return false;
    }
    garbled = false;
    if (f.payload.size() < kBlock + kHash) return false;
    const uint8_t* theirs = f.payload.data();
    Bytes sum(kHash);
    hmacSha256(_key, kBlock, mine.data(), kBlock, sum.data());
    if (memcmp(sum.data(), theirs + kBlock, kHash) != 0) return !(garbled = true);
    hmacSha256(_key, kBlock, theirs, kBlock, sum.data());
    if (!sendSession(SessionFinish, sum)) return false;
    uint8_t mixed[kBlock], sealed[kBlock + kTag];
    for (size_t i = 0; i < kBlock; i++) mixed[i] = mine[i] ^ theirs[i];
    bool ok = _minor == 5 ? gcmSeal(_key, mine.data(), nullptr, 0, mixed, kBlock, sealed)
                          : ecbEncrypt(_key, mixed, kBlock, sealed);
    memcpy(_key, sealed, kBlock);
    return ok;
  }

  // Protocol 3.1: "3.1", sixteen characters of MD5 and then the contents in base64.
  Bytes seal31(const Bytes& plain) {
    Bytes sealed = ecbSeal(_key, plain);
    Bytes text(sealed.size() * 4 / 3 + 5);
    size_t n = 0;
    if (mbedtls_base64_encode(text.data(), text.size(), &n, sealed.data(), sealed.size()) != 0) return Bytes();
    text.resize(n);
    Bytes sum = bytes("data=");
    append(sum, text);
    append(sum, bytes("||lpv=3.1||"));
    sum.insert(sum.end(), _key, _key + kBlock);
    uint8_t digest[kBlock];
    md5(sum.data(), sum.size(), digest);
    Bytes out = bytes("3.1" + toHex(digest, kBlock).substring(8, 24));
    append(out, text);
    return out;
  }

  bool open31(Bytes& p) {
    const size_t skip = 3 + 16;
    if (p.size() <= skip) return false;
    Bytes sealed(p.size());
    size_t n = 0;
    if (mbedtls_base64_decode(sealed.data(), sealed.size(), &n, p.data() + skip, p.size() - skip) != 0) return false;
    return ecbOpen(_key, sealed.data(), n, p);
  }
};

static bool contains(const Bytes& p, const char* word) {
  return std::search(p.begin(), p.end(), word, word + strlen(word)) != p.end();
}

static void readFrame(Frame& f, Values& values) {
  f.payload.push_back(0);  // the reader must not run past a number at the end
  Json in((char*)f.payload.data(), (char*)f.payload.data() + f.payload.size() - 1);
  readBody(in, values);
}

bool readValues(Address& a, const std::vector<int>& dps, Values& values, String& why,
                const std::function<bool()>& hurry) {
  Talk talk(a, why, hurry);
  if (!talk.open()) return false;
  bool session = a.version >= "3.4";
  String who = "\"devId\":\"" + a.id + "\",\"uid\":\"" + a.id + "\",\"t\":\"" + now() + "\"";
  // Two questions at most: a device that does not know the usual one says so.
  for (int round = 0; round < 2; round++) {
    uint32_t command = session ? QueryNew : Query;
    String json = session ? String("{}") : "{\"gwId\":\"" + a.id + "\"," + who + "}";
    if (a.other) {
      command = ControlNew;
      String wanted;
      for (int dp : dps) wanted += (wanted.length() > 0 ? ",\"" : "\"") + String(dp) + "\":null";
      json = "{" + who + ",\"dps\":{" + wanted + "}}";
    }
    if (!talk.send(command, json)) return talk.fail(tr("connection lost"));
    uint32_t until = millis() + kAnswerMs;
    bool again = false;
    Frame f;
    while (!again && talk.receive(f, until)) {
      if (!a.other && contains(f.payload, "data unvalid")) {
        a.other = again = true;
        break;
      }
      readFrame(f, values);
      if (!values.empty()) return true;
    }
    if (!again) break;
  }
  return talk.failSilent();
}

bool writeValues(const Address& a, const String& dps, Values& values, String& why) {
  Talk talk(a, why);
  if (!talk.open()) return false;
  bool session = a.version >= "3.4";
  uint32_t command = session ? ControlNew : Control;
  String json = session ? "{\"protocol\":5,\"t\":" + now() + ",\"data\":{\"dps\":" + dps + "}}"
                        : "{\"devId\":\"" + a.id + "\",\"uid\":\"" + a.id + "\",\"t\":\"" + now() + "\",\"dps\":" + dps + "}";
  if (!talk.send(command, json)) return talk.fail(tr("connection lost"));
  uint32_t until = millis() + kAnswerMs;
  Frame f;
  while (talk.receive(f, until)) {
    if (f.command == command) {
      return f.code == 0 || talk.fail(trf("refuses the command, code %s", String((int)f.code)));
    }
    if (f.command != Status) continue;
    // The new state is a confirmation too.
    readFrame(f, values);
    if (!values.empty()) return true;
  }
  return talk.failSilent();
}

// ---------------------------------------------------------------------------
// Finding devices
// ---------------------------------------------------------------------------

static const uint16_t kFindPorts[3] = {6666, 6667, 7000};
static const uint32_t kAskMs = 6000;
static const uint32_t kReopenMs = 60000;  // open again after this, in case it did not work at first

/// Fixed key with which all devices encrypt their announcements.
static const uint8_t* findKey() {
  static uint8_t key[kBlock];
  static bool made = false;
  if (!made) {
    const char* word = "yGAdlopoPVldABfn";
    md5((const uint8_t*)word, strlen(word), key);
    made = true;
  }
  return key;
}

void Finder::open() {
  if (_open && millis() - _openedAt < kReopenMs) return;
  close();
  _openedAt = millis();
  for (int i = 0; i < 3; i++) _udp[i].begin(kFindPorts[i]);
  _open = true;
  ask();
}

void Finder::close() {
  if (!_open) return;
  for (WiFiUDP& u : _udp) u.stop();
  _open = false;
}

/// Devices with protocol 3.5 only announce themselves when asked.
void Finder::ask() {
  _askedAt = millis();
  Bytes q = packGcm(0, AskInfo, bytes("{\"from\":\"app\",\"ip\":\"" + WiFi.localIP().toString() + "\"}"), findKey());
  if (q.empty() || !_udp[2].beginPacket(IPAddress(255, 255, 255, 255), kFindPorts[2])) return;
  _udp[2].write(q.data(), q.size());
  _udp[2].endPacket();
}

/// Decrypts an announcement; empty when it is not one.
static Bytes openNotice(const uint8_t* data, size_t n) {
  Frame f;
  if (n > kHeadGcm && frameSize(data) != 0) {
    if (frameSize(data) != n) return Bytes();
    // We ignore the checksum here: the contents have to be readable anyway.
    if (!unpack(data, n, findKey(), false, f)) {
      if (get32(data) == kPrefixGcm || n <= kHead + 8) return Bytes();
      f.payload.assign(data + kHead, data + n - 8);
      takeCode(f);
    }
    if (!f.payload.empty() && f.payload[0] == '{') return f.payload;
  } else {
    f.payload.assign(data, data + n);
  }
  Bytes plain;
  return ecbOpen(findKey(), f.payload.data(), f.payload.size(), plain) ? plain : Bytes();
}

bool Finder::next(Address& found) {
  if (!_open) return false;
  if (millis() - _askedAt > kAskMs) ask();
  uint8_t data[1024];
  for (WiFiUDP& u : _udp) {
    while (u.parsePacket() > 0) {
      int n = u.read(data, sizeof(data));
      if (n <= 0) continue;
      heard++;
      Bytes notice = openNotice(data, n);
      notice.push_back(0);
      Json in((char*)notice.data(), (char*)notice.data() + notice.size() - 1);
      if (!in.take('{')) continue;
      found = Address();
      const char* key;
      bool first = true;
      while (in.key(key, first)) {
        String* to = strcmp(key, "gwId") == 0      ? &found.id
                     : strcmp(key, "ip") == 0      ? &found.host
                     : strcmp(key, "version") == 0 ? &found.version
                                                   : nullptr;
        const char* s = to != nullptr ? in.string() : nullptr;
        if (s == nullptr) in.skip();
        else *to = s;
      }
      if (found.id.length() > 0 && found.host.length() > 0 && found.version.length() == 3) {
        understood++;
        return true;
      }
    }
  }
  return false;
}

}  // namespace tuya
