#include "ihost.h"

#include <ESPmDNS.h>
#include <Preferences.h>

#include "fetch.h"
#include "json.h"

namespace ihost {

static const int kTimeoutMs = 5000;  // the iHost passes a command on and waits for the device
static const char* const kRoot = "/open-api/v2/rest";
static const int kUnauthorized = 401;

String find() {
  IPAddress ip = MDNS.queryHost("ihost");
  String host = ip.toString();
  return host == "0.0.0.0" ? String() : host;
}

Link loadLink() {
  Link link;
  Preferences prefs;
  if (!prefs.begin("ihost", false)) return link;
  link.host = prefs.getString("adres", "");
  link.token = prefs.getString("code", "");
  prefs.end();
  return link;
}

void saveLink(const Link& link) {
  Preferences prefs;
  if (!prefs.begin("ihost", false)) return;
  prefs.putString("adres", link.host);
  prefs.putString("code", link.token);
  prefs.end();
}

/// Asks a question. Afterwards in is at the contents of "data", if present.
static Answer ask(const Link& link, const char* method, const String& path, const String& body, MemorySink& sink,
                  Json& in) {
  int code = fetchUrl("http://" + link.host + kRoot + path, sink, kTimeoutMs, body, method, link.token);
  if (code == kUnauthorized) return Answer::Refused;
  if (code != HTTP_CODE_OK || sink.length == 0) return Answer::None;
  in = Json((char*)sink.data, (char*)sink.data + sink.length);
  if (!in.take('{')) return Answer::None;
  const char* key;
  bool first = true;
  int error = -1;
  char* data = nullptr;
  while (in.key(key, first)) {
    if (strcmp(key, "error") == 0) {
      error = in.number();
      continue;
    }
    if (strcmp(key, "data") == 0) {
      in.space();
      data = in.p;
    }
    in.skip();
  }
  if (error == kUnauthorized) return Answer::Refused;
  if (error != 0 || data == nullptr) return Answer::None;
  in.p = data;
  return Answer::Ok;
}

Answer askToken(const String& host, String& token) {
  Link link;
  link.host = host;
  MemorySink sink;
  Json in(nullptr, nullptr);
  Answer a = ask(link, "GET", "/bridge/access_token?app_name=RoomDeck", "", sink, in);
  if (a != Answer::Ok) return a;
  if (!in.take('{')) return Answer::None;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    const char* value = strcmp(key, "token") == 0 ? in.string() : nullptr;
    if (value != nullptr) token = value;
    else in.skip();
  }
  return token.length() > 0 ? Answer::Ok : Answer::None;
}

/// Reads a value from a block like {"powerState":"on","updated_at":1}.
static bool readState(Json& in, const char* name, bool& value) {
  if (!in.take('{')) {
    in.skip();
    return false;
  }
  bool found = false, first = true;
  const char* key;
  while (in.key(key, first)) {
    if (strcmp(key, name) != 0) {
      in.skip();
      continue;
    }
    const char* text = in.string();
    value = text != nullptr ? strcmp(text, "on") == 0 : in.boolean();
    found = true;
  }
  return found;
}

/// Reads a device; false when it is not a switch or door sensor.
static bool readDevice(Json& in, Device& d) {
  bool power = false, contact = false, detect = false, door = false, detected = false;
  bool first = true;
  const char* key;
  if (!in.take('{')) {
    in.skip();
    return false;
  }
  while (in.key(key, first)) {
    const char* s = nullptr;
    if (strcmp(key, "serial_number") == 0 && (s = in.string()) != nullptr) d.serial = s;
    else if (strcmp(key, "name") == 0 && (s = in.string()) != nullptr) d.name = s;
    else if (strcmp(key, "display_category") == 0 && (s = in.string()) != nullptr) door = strcmp(s, "contactSensor") == 0;
    else if (strcmp(key, "online") == 0) d.online = in.boolean();
    else if (strcmp(key, "state") == 0 && in.take('{')) {
      bool firstState = true;
      while (in.key(key, firstState)) {
        if (strcmp(key, "power") == 0) power = readState(in, "powerState", d.on);
        else if (strcmp(key, "contact") == 0) contact = readState(in, "contact", detected);
        else if (strcmp(key, "detect") == 0) detect = readState(in, "detected", detected);
        else in.skip();
      }
    } else {
      in.skip();
    }
  }
  if (d.serial.length() == 0) return false;
  // A door sensor reports "contact", in older versions "detect"; true = open.
  if (door && (contact || detect)) {
    d.sensor = true;
    d.on = detected;
    return true;
  }
  return power;
}

Answer readDevices(const Link& link, std::vector<Device>& devices) {
  MemorySink sink;
  Json in(nullptr, nullptr);
  Answer a = ask(link, "GET", "/devices", "", sink, in);
  if (a != Answer::Ok) return a;
  if (!in.take('{')) return Answer::None;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    if (strcmp(key, "device_list") != 0 || !in.take('[')) {
      in.skip();
      continue;
    }
    if (in.take(']')) continue;
    do {
      Device d;
      if (readDevice(in, d)) devices.push_back(d);
    } while (in.take(','));
    in.take(']');
  }
  return Answer::Ok;
}

Answer setPower(const Link& link, const String& serial, bool on) {
  MemorySink sink;
  Json in(nullptr, nullptr);
  String body = String("{\"state\":{\"power\":{\"powerState\":\"") + (on ? "on" : "off") + "\"}}}";
  return ask(link, "PUT", "/devices/" + serial, body, sink, in);
}

}  // namespace ihost
