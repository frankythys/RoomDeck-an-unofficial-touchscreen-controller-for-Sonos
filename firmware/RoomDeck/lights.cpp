#include "lights.h"

#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>

#include <algorithm>
#include <mutex>

#include "fetch.h"
#include "ihost.h"
#include "json.h"
#include "lang.h"
#include "smartlife.h"
#include "sonos_app.h"

namespace lights {

std::atomic<uint32_t> version{1};

static const size_t kMaxLamps = 48;
static const uint32_t kPollMs = 1500;
static const uint32_t kPollOfflineMs = 10000;
static const uint32_t kFindAgainMs = 60000;  // search again for an unreachable Shelly: it may have a new address
// After a tap the wanted state briefly outweighs a reading that was already on its way.
static const uint32_t kHoldMs = 1500;
static const int kTimeoutMs = 3000;
static const uint32_t kAskTokenMs = 2000;
static const uint32_t kPairMs = 5 * 60000;  // this long we wait for permission
static const size_t kMaxList = 3900;        // more does not fit in one slot of the memory

/// A device with all its outputs, to read every address only once.
struct Device {
  String mac;
  String host;
  uint32_t dueAt = 0;
  int failures = 0;
};

static std::mutex g_mutex;
static State g_state;                 // protected by g_mutex
static std::vector<Wish> g_wishes;    // protected by g_mutex
static bool g_searchAsked = false;    // protected by g_mutex
static bool g_saveAsked = false;      // protected by g_mutex
static std::vector<std::pair<String, uint32_t>> g_holds;  // protected by g_mutex: light and until when
static std::atomic<bool> g_open{false};
static TaskHandle_t g_task = nullptr;
static std::vector<Device> g_devices;  // background task only
static uint32_t g_foundAt = 0;         // last search
static ihost::Link g_link;             // background task only
static Device g_hub;                   // background task only
static bool g_pairAsked = false;       // protected by g_mutex
static uint32_t g_pairUntil = 0;       // background task only; 0 = not linking

typedef std::lock_guard<std::mutex> Lock;

static bool passed(uint32_t at) { return (int32_t)(millis() - at) >= 0; }

static void wake() {
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

/// Only call while holding g_mutex.
static Lamp* find(const String& id) {
  for (Lamp& l : g_state.lamps) {
    if (l.id() == id) return &l;
  }
  return nullptr;
}

/// Only call while holding g_mutex.
static bool held(const String& id) {
  for (auto& h : g_holds) {
    if (h.first == id) return !passed(h.second);
  }
  return false;
}

/// Only call while holding g_mutex.
static void hold(const String& id, uint32_t ms) {
  for (auto& h : g_holds) {
    if (h.first != id) continue;
    h.second = millis() + ms;
    return;
  }
  g_holds.push_back({id, millis() + ms});
}

// ---------------------------------------------------------------------------
// Saving
// ---------------------------------------------------------------------------

// One line per light: mac, kind, output, shown, address, model and name, separated by tabs.
// The categories are stored separately.
static void load() {
  Preferences prefs;
  if (!prefs.begin("lampen", false)) return;
  String all = prefs.getString("lijst", "");
  String groups = "\n" + prefs.getString("groepen", "");
  prefs.end();
  Lock lock(g_mutex);
  int at = 0;
  while (at < (int)all.length()) {
    int end = all.indexOf('\n', at);
    if (end < 0) end = all.length();
    String field[7];
    int from = at;
    for (int i = 0; i < 7 && from <= end; i++) {
      int tab = i < 6 ? all.indexOf('\t', from) : end;
      if (tab < 0 || tab > end) tab = end;
      field[i] = all.substring(from, tab);
      from = tab + 1;
    }
    at = end + 1;
    Lamp l;
    l.mac = field[0];
    l.kind = field[1].length() == 1 ? (Kind)field[1][0] : Kind::Switch;
    if (l.mac.length() == 0 || (field[4].length() == 0 && l.isShelly())) continue;
    l.channel = field[2].toInt();
    l.shown = field[3] == "1";
    l.host = field[4];
    l.model = field[5];
    l.name = field[6];
    String key = "\n" + l.id() + "\t";
    int group = groups.indexOf(key);
    if (group >= 0) l.group = groups.substring(group + key.length(), groups.indexOf('\n', group + 1));
    g_state.lamps.push_back(l);
  }
}

static String line(const Lamp& l) {
  return l.mac + "\t" + (char)l.kind + "\t" + String(l.channel) + "\t" + (l.shown ? "1" : "0") + "\t" + l.host + "\t" +
         l.model + "\t" + l.name + "\n";
}

static void save() {
  std::vector<Lamp> lamps = state().lamps;
  size_t length = 0;
  for (const Lamp& l : lamps) length += line(l).length();
  String all, groups;
  for (const Lamp& l : lamps) {
    // When the list is too long, what is not on the screen goes first.
    if (length > kMaxList && !l.shown) {
      length -= line(l).length();
      continue;
    }
    all += line(l);
    if (l.group.length() > 0) groups += l.id() + "\t" + l.group + "\n";
  }
  Preferences prefs;
  if (!prefs.begin("lampen", false)) return;
  prefs.putString("lijst", all);
  prefs.putString("groepen", groups);
  prefs.end();
}

// ---------------------------------------------------------------------------
// Talking to a Shelly
// ---------------------------------------------------------------------------

/// Fetches an answer; false when the Shelly does not answer or answers with an error.
static bool get(const String& host, const String& path, MemorySink& sink) {
  return fetchUrl("http://" + host + path, sink, kTimeoutMs) == HTTP_CODE_OK && sink.length > 0;
}

static Json reader(MemorySink& sink) { return Json((char*)sink.data, (char*)sink.data + sink.length); }

/// Recognizes "switch:0" and "light:0".
static bool isOutput(const char* key, Kind& kind, int& channel) {
  bool light = strncmp(key, "light:", 6) == 0;
  kind = light ? Kind::Light : Kind::Switch;
  if (!light && strncmp(key, "switch:", 7) != 0) return false;
  channel = atoi(key + (light ? 6 : 7));
  return true;
}

/// Reads the state of all outputs.
static bool readStatus(const String& host, std::vector<Lamp>& outputs) {
  MemorySink sink;
  if (!get(host, "/rpc/Shelly.GetStatus", sink)) return false;
  Json in = reader(sink);
  if (!in.take('{')) return false;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    Lamp l;
    if (!isOutput(key, l.kind, l.channel) || !in.take('{')) {
      in.skip();
      continue;
    }
    bool firstField = true;
    while (in.key(key, firstField)) {
      if (strcmp(key, "output") == 0) l.on = in.boolean();
      else if (strcmp(key, "brightness") == 0) l.brightness = in.number();
      else in.skip();
    }
    outputs.push_back(l);
  }
  return true;
}

/// Takes over the names that are set in the Shelly itself.
static void readNames(const String& host, std::vector<Lamp>& outputs) {
  MemorySink sink;
  if (!get(host, "/rpc/Shelly.GetConfig", sink)) return;
  Json in = reader(sink);
  if (!in.take('{')) return;
  const char* key;
  bool first = true;
  while (in.key(key, first)) {
    Kind kind;
    int channel;
    if (!isOutput(key, kind, channel) || !in.take('{')) {
      in.skip();
      continue;
    }
    bool firstField = true;
    while (in.key(key, firstField)) {
      const char* name = strcmp(key, "name") == 0 ? in.string() : nullptr;
      if (name == nullptr) {
        in.skip();
        continue;
      }
      for (Lamp& l : outputs) {
        if (l.kind == kind && l.channel == channel) l.name = name;
      }
    }
  }
}

enum class Shelly : uint8_t { None, Ok, Locked, Old };

/// Asks what is at this address.
static Shelly identify(const String& host, String& mac, String& model) {
  MemorySink sink;
  if (!get(host, "/shelly", sink)) return Shelly::None;
  Json in = reader(sink);
  if (!in.take('{')) return Shelly::None;
  const char* key;
  bool first = true, locked = false;
  int gen = 1;  // the first generation does not report gen
  while (in.key(key, first)) {
    const char* s = nullptr;
    if (strcmp(key, "gen") == 0) gen = in.number();
    else if (strcmp(key, "auth_en") == 0) locked = in.boolean();
    else if (strcmp(key, "mac") == 0 && (s = in.string()) != nullptr) mac = s;
    else if (strcmp(key, "app") == 0 && (s = in.string()) != nullptr) model = s;
    else in.skip();
  }
  if (mac.length() == 0) return Shelly::None;
  if (gen < 2) return Shelly::Old;
  return locked ? Shelly::Locked : Shelly::Ok;
}

// ---------------------------------------------------------------------------
// Background task
// ---------------------------------------------------------------------------

/// Rebuilds the devices from the list of lights.
static void listDevices() {
  std::vector<Device> old;
  old.swap(g_devices);
  Lock lock(g_mutex);
  for (const Lamp& l : g_state.lamps) {
    if (!l.isShelly()) continue;
    if (std::any_of(g_devices.begin(), g_devices.end(), [&](const Device& d) { return d.mac == l.mac; })) continue;
    Device d;
    d.mac = l.mac;
    d.host = l.host;
    for (const Device& o : old) {
      if (o.mac == l.mac && o.host == l.host) d = o;
    }
    g_devices.push_back(d);
  }
}

/// Addresses of all Shellys that announce themselves over mDNS, plus the ones we knew.
static std::vector<String> hosts() {
  std::vector<String> found;
  auto add = [&](const String& host) {
    if (std::find(found.begin(), found.end(), host) == found.end()) found.push_back(host);
  };
  // A single question sometimes gets lost over wifi.
  for (int round = 0; round < 2; round++) {
    int n = MDNS.queryService("shelly", "tcp");
    for (int i = 0; i < n; i++) {
      String host = MDNS.address(i).toString();
      if (host != "0.0.0.0") add(host);
    }
  }
  for (const Lamp& l : state().lamps) {
    if (l.isShelly()) add(l.host);
  }
  return found;
}

/// Devices of the iHost as lights.
static std::vector<Lamp> hubLamps(const std::vector<ihost::Device>& devices) {
  std::vector<Lamp> lamps;
  for (const ihost::Device& d : devices) {
    Lamp l;
    l.mac = d.serial;
    l.kind = d.sensor ? Kind::Sensor : Kind::Hub;
    l.model = "iHost";
    l.name = d.name;
    l.online = d.online;
    l.on = d.on;
    lamps.push_back(l);
  }
  return lamps;
}

static void setHub(Hub hub) {
  {
    Lock lock(g_mutex);
    if (g_state.hub == hub) return;
    g_state.hub = hub;
  }
  version++;
}

/// The iHost no longer knows our access code: link again.
static void unlink() {
  g_link.token = "";
  ihost::saveLink(g_link);
  {
    Lock lock(g_mutex);
    for (Lamp& l : g_state.lamps) {
      if (l.viaHub()) l.online = false;
    }
  }
  setHub(Hub::Found);
}

/// Searches for the iHost and adds its devices to found.
static void searchHub(std::vector<Lamp>& found) {
  String host = ihost::find();
  if (host.length() > 0 && host != g_link.host) {
    g_link.host = host;
    if (g_link.token.length() > 0) ihost::saveLink(g_link);
  }
  if (g_link.token.length() == 0) {
    if (g_pairUntil == 0) setHub(host.length() > 0 ? Hub::Found : Hub::None);
    return;
  }
  std::vector<ihost::Device> devices;
  ihost::Answer a = ihost::readDevices(g_link, devices);
  if (a == ihost::Answer::Refused) unlink();
  if (a != ihost::Answer::Ok) return;
  for (const Lamp& l : hubLamps(devices)) found.push_back(l);
}

static void doSearch() {
  std::vector<Lamp> found;
  int locked = 0, old = 0;
  bool mdns = MDNS.begin("roomdeck");
  for (const String& host : hosts()) {
    String mac, model;
    Shelly answer = identify(host, mac, model);
    if (answer == Shelly::Locked) locked++;
    if (answer == Shelly::Old) old++;
    if (answer != Shelly::Ok) continue;
    std::vector<Lamp> outputs;
    if (!readStatus(host, outputs)) continue;
    readNames(host, outputs);
    for (Lamp& l : outputs) {
      l.mac = mac;
      l.host = host;
      l.model = model;
      l.online = true;
      if (l.name.length() == 0) l.name = trf("Output %s", String(l.channel + 1));
      found.push_back(l);
    }
  }
  searchHub(found);
  if (mdns) MDNS.end();
  {
    Lock lock(g_mutex);
    std::vector<Lamp>& lamps = g_state.lamps;
    // What no longer answers only stays when it is on the screen.
    lamps.erase(std::remove_if(lamps.begin(), lamps.end(),
                               [&](const Lamp& l) {
                                 return !l.shown && !l.viaLife() && std::none_of(found.begin(), found.end(),
                                                                 [&](const Lamp& f) { return f.id() == l.id(); });
                               }),
                lamps.end());
    for (const Lamp& f : found) {
      Lamp* known = find(f.id());
      if (known == nullptr) {
        if (lamps.size() < kMaxLamps) lamps.push_back(f);
        continue;
      }
      known->host = f.host;
      known->model = f.model;
      known->online = f.online;
      if (!held(f.id())) {
        known->on = f.on;
        known->brightness = f.brightness;
      }
    }
    g_state.locked = locked;
    g_state.old = old;
    g_state.searching = false;
    g_state.searched = true;
  }
  g_foundAt = millis();
  listDevices();
  save();
  version++;
}

/// Copies readings into the lights for which mine is true.
template <typename Mine>
static void report(const std::vector<Lamp>& outputs, Mine mine) {
  bool changed = false;
  {
    Lock lock(g_mutex);
    for (Lamp& l : g_state.lamps) {
      if (!mine(l)) continue;
      const Lamp* now = nullptr;
      for (const Lamp& o : outputs) {
        if (o.mac == l.mac && o.kind == l.kind && o.channel == l.channel) now = &o;
      }
      bool online = now != nullptr && now->online;
      if (l.online != online) {
        l.online = online;
        changed = true;
      }
      if (!online || held(l.id()) ||
          (l.on == now->on && l.brightness == now->brightness && l.hue == now->hue && l.move == now->move)) {
        continue;
      }
      l.on = now->on;
      l.brightness = now->brightness;
      l.hue = now->hue;
      l.move = now->move;
      changed = true;
    }
  }
  if (changed) version++;
}

/// Reads a device, or with hub everything of the iHost, and updates the states.
static void poll(Device& d, bool hub) {
  std::vector<Lamp> outputs;
  bool ok;
  if (hub) {
    std::vector<ihost::Device> devices;
    ihost::Answer a = ihost::readDevices(g_link, devices);
    if (a == ihost::Answer::Refused) unlink();
    ok = a == ihost::Answer::Ok;
    outputs = hubLamps(devices);
  } else {
    ok = readStatus(d.host, outputs);
    for (Lamp& o : outputs) {
      o.mac = d.mac;
      o.online = true;
    }
  }
  d.failures = ok ? 0 : d.failures + 1;
  bool offline = d.failures >= 2;
  d.dueAt = millis() + (offline ? kPollOfflineMs : kPollMs);
  if (!ok && !offline) return;
  report(outputs, [&](const Lamp& l) { return hub ? l.viaHub() : l.mac == d.mac; });
}

/// Sends a wish to a Shelly.
static bool setShelly(const Lamp& lamp, const Wish& w) {
  String path = String(lamp.dimmable() ? "/rpc/Light.Set" : "/rpc/Switch.Set") + "?id=" + String(lamp.channel) +
                "&on=" + (w.on ? "true" : "false");
  if (w.brightness > 0) path += "&brightness=" + String(w.brightness);
  MemorySink sink;
  return get(lamp.host, path, sink);
}

static void execute(const Wish& w) {
  Lamp lamp;
  {
    Lock lock(g_mutex);
    Lamp* l = find(w.id);
    if (l == nullptr) return;
    lamp = *l;
  }
  bool ok;
  if (lamp.viaHub()) {
    ok = ihost::setPower(g_link, lamp.mac, w.on) == ihost::Answer::Ok;
  } else {
    ok = setShelly(lamp, w);
  }
  {
    Lock lock(g_mutex);
    hold(w.id, ok ? kHoldMs : 0);
  }
  if (ok) return;
  // Read right away, so the screen shows the real state again.
  if (lamp.viaHub()) g_hub.dueAt = millis();
  for (Device& d : g_devices) {
    if (d.mac == lamp.mac) d.dueAt = millis();
  }
  app::notify(trf("%s does not respond", lamp.name), false);
}

/// life = a wish for Smart Life, otherwise one for the rest.
static bool takeWish(Wish& w, bool life) {
  Lock lock(g_mutex);
  for (size_t i = 0; i < g_wishes.size(); i++) {
    const Lamp* l = find(g_wishes[i].id);
    if (l != nullptr && l->viaLife() != life) continue;
    w = g_wishes[i];
    g_wishes.erase(g_wishes.begin() + i);
    return true;
  }
  return false;
}

static bool take(bool& asked) {
  Lock lock(g_mutex);
  bool was = asked;
  asked = false;
  return was;
}

static bool hasHubLamps() {
  Lock lock(g_mutex);
  return std::any_of(g_state.lamps.begin(), g_state.lamps.end(), [](const Lamp& l) { return l.viaHub() && l.shown; });
}

/// Asks the iHost for access; it only gives it after a tap on Allow.
static void pairOnce() {
  static uint32_t askedAt = 0;
  if (!passed(askedAt + kAskTokenMs)) return;
  askedAt = millis();
  String token;
  if (ihost::askToken(g_link.host, token) == ihost::Answer::Ok) {
    g_pairUntil = 0;
    g_link.token = token;
    ihost::saveLink(g_link);
    g_hub = Device();
    setHub(Hub::Linked);
    app::notify(tr("iHost linked"), true);
    search();
  } else if (passed(g_pairUntil)) {
    g_pairUntil = 0;
    setHub(Hub::Found);
    app::notify(tr("The iHost did not give permission"), false);
  }
}

/// Does a piece of work; false when there was nothing to do.
static bool work() {
  Wish w;
  if (takeWish(w, false)) {
    execute(w);
    return true;
  }
  if (take(g_saveAsked)) {
    save();
    return true;
  }
  if (take(g_searchAsked)) {
    doSearch();
    return true;
  }
  if (take(g_pairAsked)) {
    g_pairUntil = millis() + kPairMs;
    setHub(Hub::Pairing);
  }
  if (g_pairUntil != 0) pairOnce();
  if (!g_open) return false;
  bool lost = false;
  if (g_link.token.length() > 0 && hasHubLamps()) {
    if (passed(g_hub.dueAt)) {
      poll(g_hub, true);
      return true;
    }
    lost = g_hub.failures >= 2;
  }
  for (Device& d : g_devices) {
    if (passed(d.dueAt)) {
      poll(d, false);
      return true;
    }
    lost = lost || d.failures >= 2;
  }
  if (lost && passed(g_foundAt + kFindAgainMs)) {
    doSearch();
    return true;
  }
  return false;
}

static void lampTask(void*) {
  listDevices();
  while (true) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (!work()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(g_open || g_pairUntil != 0 ? 100 : 1000));
  }
}

// ---------------------------------------------------------------------------
// From the screen
// ---------------------------------------------------------------------------

State state() {
  Lock lock(g_mutex);
  return g_state;
}

void begin() {
  load();
  g_link = ihost::loadLink();
  if (g_link.token.length() > 0) g_state.hub = Hub::Linked;
  xTaskCreatePinnedToCore(lampTask, "lights", 8192, nullptr, 1, &g_task, 0);
  smartlife::begin();
}

void setOpen(bool open) {
  if (g_open.exchange(open) != open && open) wake();
  smartlife::setOpen(open);
}

void search() {
  {
    Lock lock(g_mutex);
    if (g_state.searching) return;
    g_state.searching = true;
    g_searchAsked = true;
  }
  version++;
  wake();
}

void pairHub() {
  {
    Lock lock(g_mutex);
    if (g_state.hub != Hub::Found) return;
    g_pairAsked = true;
  }
  wake();
}

/// Only call while holding g_mutex. A new wish replaces the previous one.
/// light = a brightness or color was chosen.
static void wish(const Lamp& l, bool light = false) {
  Wish w;
  w.id = l.id();
  w.on = l.on;
  if (l.dimmable() && l.on) w.brightness = l.brightness;
  w.light = light;
  w.hue = l.hue;
  w.move = l.move;
  hold(w.id, kTimeoutMs * (l.viaLife() ? 4 : 2));  // until the device has answered
  for (Wish& have : g_wishes) {
    if (have.id != w.id) continue;
    w.light = w.on && (light || have.light);
    have = w;
    return;
  }
  g_wishes.push_back(w);
}

/// Wakes the task that controls this light.
static void wakeFor(const String& id) {
  bool life;
  {
    Lock lock(g_mutex);
    const Lamp* l = find(id);
    life = l != nullptr && l->viaLife();
  }
  if (life) smartlife::wake();
  else wake();
}

void setOn(const String& id, bool on) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr || l->kind == Kind::Sensor || l->kind == Kind::Cover) return;
    l->on = on;
    wish(*l);
  }
  version++;
  wakeFor(id);
}

void setBrightness(const String& id, int brightness) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr || !l->dimmable()) return;
    l->brightness = constrain(brightness, 1, 100);
    l->on = true;
    wish(*l, true);
  }
  version++;
  wakeFor(id);
}

void setHue(const String& id, int hue) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr || l->kind != Kind::Colour) return;
    l->hue = hue;
    l->on = true;
    if (l->brightness < 1) l->brightness = 100;
    wish(*l, true);
  }
  version++;
  wakeFor(id);
}

void moveCover(const String& id, int move) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr || l->kind != Kind::Cover) return;
    l->move = move;
    wish(*l);
  }
  version++;
  wakeFor(id);
}

void setShown(const String& id, bool shown) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr) return;
    l->shown = shown;
    g_saveAsked = true;
  }
  version++;
  wake();
}

void setName(const String& id, const String& name) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr) return;
    l->name = name;
    g_saveAsked = true;
  }
  version++;
  wake();
}

void setGroup(const String& id, const String& group) {
  {
    Lock lock(g_mutex);
    Lamp* l = find(id);
    if (l == nullptr) return;
    l->group = group;
    g_saveAsked = true;
  }
  version++;
  wake();
}

// ---------------------------------------------------------------------------
// From the Smart Life task
// ---------------------------------------------------------------------------

bool takeLifeWish(Wish& w) { return takeWish(w, true); }

bool lifeWishWaits(const String& mac) {
  Lock lock(g_mutex);
  return std::any_of(g_wishes.begin(), g_wishes.end(), [&](const Wish& w) {
    const Lamp* l = find(w.id);
    return l != nullptr && l->viaLife() && l->mac != mac;
  });
}

void finishWish(const String& id, bool ok) {
  Lock lock(g_mutex);
  // A newer wish that is already waiting keeps outweighing the reading.
  for (const Wish& w : g_wishes) {
    if (w.id == id) return;
  }
  hold(id, ok ? kHoldMs : 0);
}

void reportLife(const String& mac, const std::vector<Lamp>& outputs) {
  report(outputs, [&](const Lamp& l) { return l.viaLife() && l.mac == mac; });
}

void replaceLife(const std::vector<Lamp>& found) {
  {
    Lock lock(g_mutex);
    std::vector<Lamp>& lamps = g_state.lamps;
    lamps.erase(std::remove_if(lamps.begin(), lamps.end(),
                               [&](const Lamp& l) {
                                 return l.viaLife() && std::none_of(found.begin(), found.end(),
                                                                    [&](const Lamp& f) { return f.id() == l.id(); });
                               }),
                lamps.end());
    for (const Lamp& f : found) {
      if (find(f.id()) == nullptr && lamps.size() < kMaxLamps) lamps.push_back(f);
    }
    g_saveAsked = true;
  }
  version++;
  wake();
}

}  // namespace lights
