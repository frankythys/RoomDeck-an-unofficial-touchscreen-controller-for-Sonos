#include "smartlife.h"

#include "faults.h"

#include <Preferences.h>
#include <WiFi.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#include "lang.h"
#include "lights.h"
#include "sonos_app.h"
#include "tuya_cloud.h"
#include "tuya_crypt.h"
#include "tuya_lan.h"

namespace smartlife {

using lights::Kind;
using lights::Lamp;
using tuya::Part;

static const uint32_t kPollMs = 4000;
static const uint32_t kPollHiddenMs = 15000;  // not on the Lights screen
static const uint32_t kPollOfflineMs = 10000;
static const uint32_t kCheckMs = 800;         // after a command, check whether it worked
static const uint32_t kRetryMs = 5000;        // this long we retry a command
static const uint32_t kRestMs = 200;          // rest between two connections with the same device
static const int kOffline = 3;                // this many failed readings in a row = no answer
static const uint32_t kDimMs = 250;           // between two steps while dragging a slider
static const uint32_t kScanMs = 2000;
static const uint32_t kScanMaxMs = 5 * 60000;

/// A device with all its controls.
struct Unit {
  tuya::Address at;
  String name;
  std::vector<Part> parts;
  std::vector<Lamp> lamps;  // one per control, with the last state read
  uint32_t dueAt = 0;
  int failures = 0;
  uint32_t talkedAt = 0;  // end of the last connection
  bool answered = false;  // answers; a single missed reading does not count
  String why;             // or why not
};

static std::mutex g_mutex;
static State g_state;                 // protected by g_mutex
static String g_userCode;             // protected by g_mutex; empty = nothing asked
static bool g_cancelled = false;      // protected by g_mutex
static std::atomic<bool> g_open{false};
static TaskHandle_t g_task = nullptr;
// Background task only:
static std::vector<Unit> g_units;
static tuya::Finder g_finder;
static std::unique_ptr<tuya::Login> g_login;
static uint32_t g_scanUntil = 0, g_scanAt = 0;
static uint32_t g_wishAt = 0;  // no new command before this

typedef std::lock_guard<std::mutex> Lock;

static bool passed(uint32_t at) { return (int32_t)(millis() - at) >= 0; }

/// Counts which devices were found and answer; shown in the Smart Life panel.
static void count(State& s) {
  s.units = g_units.size();
  s.located = s.answering = 0;
  s.trouble = "";
  for (const Unit& u : g_units) {
    if (u.at.host.length() > 0) s.located++;
    if (u.answered) s.answering++;
    else if (s.trouble.length() == 0 && u.failures >= kOffline && u.why.length() > 0) s.trouble = u.name + ": " + u.why;
  }
  s.heard = g_finder.heard;
  s.understood = g_finder.understood;
}

static void setStage(State s) {
  count(s);
  {
    Lock lock(g_mutex);
    g_state = s;
  }
  lights::version++;
}

static void setStage(Stage stage) {
  State s;
  s.stage = stage;
  s.viaHub = state().viaHub;
  setStage(s);
}

static bool cancelled() {
  Lock lock(g_mutex);
  return g_cancelled;
}

// ---------------------------------------------------------------------------
// Saving: one slot per device, with tabs between the fields
// ---------------------------------------------------------------------------

static std::vector<String> split(const String& s, char mark) {
  std::vector<String> out;
  int from = 0;
  while (true) {
    int at = s.indexOf(mark, from);
    if (at < 0) break;
    out.push_back(s.substring(from, at));
    from = at + 1;
  }
  out.push_back(s.substring(from));
  return out;
}

static String pack(const Part& p) {
  String s = String((char)p.kind) + ":" + String(p.dp);
  if (p.kind == Part::Kind::Cover) return s + ":" + p.words[0] + ":" + p.words[1] + ":" + p.words[2];
  if (p.kind == Part::Kind::Light) {
    for (int v : {p.mode, p.bright, p.brightMin, p.brightMax, p.colour, p.shortColour ? 1 : 0}) s += ":" + String(v);
  }
  return s;
}

static bool unpack(const String& s, Part& p) {
  std::vector<String> f = split(s, ':');
  if (f.size() < 2 || f[0].length() != 1) return false;
  p.kind = (Part::Kind)f[0][0];
  p.dp = f[1].toInt();
  if (p.kind == Part::Kind::Cover) {
    if (f.size() != 5) return false;
    for (int i = 0; i < 3; i++) p.words[i] = f[2 + i];
  } else if (p.kind == Part::Kind::Light) {
    if (f.size() != 8) return false;
    p.mode = f[2].toInt();
    p.bright = f[3].toInt();
    p.brightMin = f[4].toInt();
    p.brightMax = f[5].toInt();
    p.colour = f[6].toInt();
    p.shortColour = f[7] == "1";
  }
  return p.dp > 0;
}

/// Makes a light of every control.
static void makeLamps(Unit& u, const String& name) {
  u.lamps.clear();
  for (size_t i = 0; i < u.parts.size(); i++) {
    const Part& p = u.parts[i];
    Lamp l;
    l.mac = u.at.id;
    l.channel = p.dp;
    l.model = "Smart Life";
    l.name = u.parts.size() > 1 ? name + " " + String((int)i + 1) : name;
    if (p.kind == Part::Kind::Cover) l.kind = Kind::Cover;
    else if (p.kind == Part::Kind::Switch || (p.bright == 0 && p.colour == 0)) l.kind = Kind::Socket;
    else l.kind = p.colour != 0 ? Kind::Colour : Kind::White;
    u.lamps.push_back(l);
  }
}

static void load() {
  Preferences prefs;
  if (!prefs.begin("smartlife", false)) return;
  std::vector<Lamp> known = lights::state().lamps;
  int total = prefs.getInt("aantal", 0);
  for (int i = 0; i < total; i++) {
    std::vector<String> f = split(prefs.getString(("t" + String(i)).c_str(), ""), '\t');
    if (f.size() != 6) continue;
    Unit u;
    u.at.id = f[0];
    u.at.key = f[1];
    u.at.host = f[2];
    u.at.version = f[3];
    u.at.other = f[4] == "1";
    for (const String& part : split(f[5], ';')) {
      Part p;
      if (unpack(part, p)) u.parts.push_back(p);
    }
    for (const Lamp& l : known) {
      if (l.mac == u.at.id) u.name = l.name;
    }
    makeLamps(u, u.name);
    g_units.push_back(u);
  }
  prefs.end();
}

/// Saves a device; index is its place in g_units.
static void save(Preferences& prefs, size_t index) {
  const Unit& u = g_units[index];
  String parts;
  for (const Part& p : u.parts) parts += (parts.length() > 0 ? ";" : "") + pack(p);
  prefs.putString(("t" + String((int)index)).c_str(), u.at.id + "\t" + u.at.key + "\t" + u.at.host + "\t" + u.at.version +
                                                          "\t" + (u.at.other ? "1" : "0") + "\t" + parts);
}

static void save(const Unit& u) {
  Preferences prefs;
  if (!prefs.begin("smartlife", false)) return;
  save(prefs, &u - g_units.data());
  prefs.end();
}

static void saveAll() {
  Preferences prefs;
  if (!prefs.begin("smartlife", false)) return;
  prefs.clear();
  for (size_t i = 0; i < g_units.size(); i++) save(prefs, i);
  prefs.putInt("aantal", g_units.size());
  prefs.end();
}

// ---------------------------------------------------------------------------
// Translating states
// ---------------------------------------------------------------------------

static int hexAt(const String& s, int from, int n) { return strtol(s.substring(from, from + n).c_str(), nullptr, 16); }

/// Reads a color: hhhhssssvvvv (up to 1000) or rrggbbhhhhssvv (up to 255).
static bool readColour(const String& s, int& hue, int& percent) {
  if (s.length() == 12) {
    hue = hexAt(s, 0, 4) % 360;
    percent = (hexAt(s, 8, 4) + 5) / 10;
  } else if (s.length() == 14) {
    hue = hexAt(s, 6, 4) % 360;
    percent = (hexAt(s, 12, 2) * 100 + 127) / 255;
  } else {
    return false;
  }
  percent = constrain(percent, 1, 100);
  return true;
}

/// The brightest color for a hue, or white for kNoHue.
static void toRgb(int hue, int value, int rgb[3]) {
  for (int i = 0; i < 3; i++) {
    // Every primary color is full up to 60 degrees from its place and gone from 120.
    int away = abs((hue - i * 120 + 540) % 360 - 180);
    rgb[i] = hue < 0 ? value : value * constrain(120 - away, 0, 60) / 60;
  }
}

static String writeColour(const Part& p, int hue, int percent) {
  char out[48];
  int h = hue < 0 ? 0 : hue;
  if (p.shortColour) {
    snprintf(out, sizeof(out), "%04x%04x%04x", h, hue < 0 ? 0 : 1000, percent * 10);
  } else {
    int rgb[3], value = percent * 255 / 100;
    toRgb(hue, value, rgb);
    snprintf(out, sizeof(out), "%02x%02x%02x%04x%02x%02x", rgb[0], rgb[1], rgb[2], h, hue < 0 ? 0 : 255, value);
  }
  return out;
}

static void applyLight(Part& p, const tuya::Values& values, Lamp& l) {
  const String* mode = tuya::valueOf(values, p.mode);
  const String* bright = tuya::valueOf(values, p.bright);
  const String* colour = tuya::valueOf(values, p.colour);
  if (p.colour != 0 && colour != nullptr && (colour->length() == 12 || colour->length() == 14)) {
    p.shortColour = colour->length() == 12;  // what the device uses itself is certainly right
  }
  bool coloured = p.colour != 0 && (p.bright == 0 || (mode != nullptr ? *mode == "colour" : l.hue != lights::kNoHue));
  int hue, percent;
  if (coloured) {
    if (colour != nullptr && readColour(*colour, hue, percent)) {
      // Without saturation it is white.
      bool white = colour->length() == 12 ? hexAt(*colour, 4, 4) == 0 : hexAt(*colour, 10, 2) == 0;
      l.hue = white ? lights::kNoHue : hue;
      l.brightness = percent;
    }
    return;
  }
  l.hue = lights::kNoHue;
  if (bright != nullptr) l.brightness = constrain((bright->toInt() * 100 + p.brightMax / 2) / p.brightMax, 1, 100);
}

static void takeValues(Unit& u, const tuya::Values& values) {
  for (size_t i = 0; i < u.parts.size(); i++) {
    Part& p = u.parts[i];
    Lamp& l = u.lamps[i];
    const String* v = tuya::valueOf(values, p.dp);
    if (p.kind == Part::Kind::Cover) {
      for (int w = 0; v != nullptr && w < 3; w++) {
        if (*v == p.words[w]) l.move = 1 - w;
      }
      continue;
    }
    if (v != nullptr) l.on = *v == "true";
    if (p.kind == Part::Kind::Light) applyLight(p, values, l);
  }
}

/// Turns a wish into data points.
static String toDps(const Part& p, const lights::Wish& w) {
  auto pair = [](int dp, const String& value) { return "\"" + String(dp) + "\":" + value; };
  auto quoted = [](const String& s) { return "\"" + s + "\""; };
  if (p.kind == Part::Kind::Cover) return "{" + pair(p.dp, quoted(p.words[1 - w.move])) + "}";
  String dps = pair(p.dp, w.on ? "true" : "false");
  if (p.kind == Part::Kind::Light && w.on && w.light) {
    bool white = w.hue == lights::kNoHue && p.bright != 0;
    if (p.mode != 0) dps += "," + pair(p.mode, quoted(white ? "white" : "colour"));
    if (white) dps += "," + pair(p.bright, String(std::max(p.brightMin, w.brightness * p.brightMax / 100)));
    else if (p.colour != 0) dps += "," + pair(p.colour, quoted(writeColour(p, w.hue, w.brightness)));
  }
  return "{" + dps + "}";
}

// ---------------------------------------------------------------------------
// Background task
// ---------------------------------------------------------------------------

static void report(Unit& u, bool online) {
  for (Lamp& l : u.lamps) l.online = online;
  lights::reportLife(u.at.id, u.lamps);
}

static std::vector<int> dpsOf(const Unit& u) {
  std::vector<int> dps;
  for (const Part& p : u.parts) {
    for (int dp : {p.dp, p.mode, p.bright, p.colour}) {
      if (dp != 0) dps.push_back(dp);
    }
  }
  return dps;
}

static void noteCounts() {
  State s = state();
  State before = s;
  count(s);
  if (s.located == before.located && s.answering == before.answering && (s.heard == 0) == (before.heard == 0) &&
      s.trouble == before.trouble) {
    return;
  }
  if (s.answering == 0 && before.answering > 0) {
    // Everything gone at once: that is not one device.
    for (const Unit& u : g_units) {
      if (u.why.length() == 0) continue;
      faults::note("Smart Life: nothing answers, " + u.why);
      break;
    }
  }
  setStage(s);
}

static void poll(Unit& u, bool shown) {
  tuya::Values values;
  bool other = u.at.other;
  // A tap goes first: we break off this reading and do it again later.
  bool stopped = false;
  bool ok = tuya::readValues(u.at, dpsOf(u), values, u.why, [&] {
    stopped = stopped || lights::lifeWishWaits(u.at.id);
    return stopped;
  });
  u.talkedAt = millis();
  if (stopped && !ok) {
    u.dueAt = millis() + kCheckMs;
    return;
  }
  u.failures = ok ? 0 : u.failures + 1;
  bool offline = u.failures >= kOffline;
  u.dueAt = millis() + (offline ? kPollOfflineMs : shown ? kPollMs : kPollHiddenMs);
  if (u.failures > 0 && !offline) u.dueAt = millis() + kPollMs;
  if (u.at.other != other) save(u);
  if (ok) takeValues(u, values);
  if (ok || offline) report(u, ok);
  u.answered = ok || (u.answered && !offline);
  if (ok) u.why = "";
  noteCounts();
}

static void execute(const lights::Wish& w) {
  for (Unit& u : g_units) {
    for (size_t i = 0; i < u.parts.size(); i++) {
      if (u.lamps[i].id() != w.id) continue;
      String dps = toDps(u.parts[i], w);
      tuya::Values values;
      bool ok = false;
      // A device that is just talking to the app sometimes refuses a first connection.
      String why;
      uint32_t until = millis() + kRetryMs;
      for (int round = 0; round < 5 && !ok && !(round > 0 && passed(until)); round++) {
        if (round > 0) delay(300 * round);
        uint32_t since = millis() - u.talkedAt;
        if (since < kRestMs) delay(kRestMs - since);
        ok = tuya::writeValues(u.at, dps, values, why);
        u.talkedAt = millis();
        if (u.at.host.length() == 0) break;
      }
      if (ok) {
        Lamp& l = u.lamps[i];
        u.failures = 0;
        l.on = w.on;
        l.move = w.move;
        if (w.light) {
          l.hue = w.hue;
          l.brightness = w.brightness;
        }
        takeValues(u, values);
      }
      lights::finishWish(w.id, ok);
      u.dueAt = millis() + (ok ? kCheckMs : 0);
      if (ok) return;
      lights::reportLife(u.at.id, u.lamps);  // back to what we read last
      String name;
      for (const Lamp& l : lights::state().lamps) {
        if (l.id() == w.id) name = l.name;
      }
      app::notify(name + ": " + why, false);
      return;
    }
  }
}

/// Takes over addresses of devices that announce themselves.
static void find() {
  // Only listen while something is missing.
  bool missing = std::any_of(g_units.begin(), g_units.end(),
                             [](const Unit& u) { return u.at.host.length() == 0 || u.failures >= 2; });
  if (!missing) return g_finder.close();
  g_finder.open();
  tuya::Address found;
  while (g_finder.next(found)) {
    for (Unit& u : g_units) {
      if (u.at.id != found.id || (u.at.host == found.host && u.at.version == found.version)) continue;
      u.at.host = found.host;
      u.at.version = found.version;
      if (found.version == "3.2") u.at.other = true;
      u.dueAt = millis();
      save(u);
    }
  }
}

static void stopPairing(const String& message, const String& error = "") {
  State s;
  s.error = error;  // copy first: the text may belong to g_login
  g_login.reset();
  setStage(s);
  if (message.length() > 0) app::notify(message, false);
}

static void startPairing(const String& userCode) {
  setStage(Stage::Asking);
  g_login.reset(new tuya::Login());
  tuya::Login::Answer a = g_login->start(userCode);
  if (cancelled()) return stopPairing("");
  if (a == tuya::Login::Answer::Refused) return stopPairing(tr("Smart Life does not accept this user code"));
  if (a != tuya::Login::Answer::Ok) return stopPairing(tr("Cannot reach Smart Life"), g_login->error());
  g_scanUntil = millis() + kScanMaxMs;
  g_scanAt = millis() + kScanMs;
  State s;
  s.stage = Stage::Scan;
  s.qr = g_login->qrText();
  setStage(s);
}

static void fetch() {
  setStage(Stage::Fetching);
  std::vector<tuya::Found> found;
  int viaHub = 0;
  bool ok = g_login->devices(found, viaHub, [](int done, int total) {
    State s;
    s.stage = Stage::Fetching;
    s.done = done + 1;
    s.total = total;
    setStage(s);
    return !cancelled();
  });
  if (!ok) return stopPairing(cancelled() ? "" : tr("Could not fetch the devices"), g_login->error());
  std::vector<Unit> units;
  std::vector<Lamp> lamps;
  for (const tuya::Found& f : found) {
    if (f.parts.empty()) continue;
    Unit u;
    u.at.id = f.id;
    u.at.key = f.key;
    for (const Unit& old : g_units) {
      if (old.at.id != f.id) continue;
      u.at.host = old.at.host;
      u.at.version = old.at.version;
      u.at.other = old.at.other;
    }
    u.parts = f.parts;
    u.name = f.name;
    makeLamps(u, f.name);
    lamps.insert(lamps.end(), u.lamps.begin(), u.lamps.end());
    units.push_back(u);
  }
  g_units.swap(units);
  saveAll();
  lights::replaceLife(lamps);
  g_login.reset();
  State s;
  s.viaHub = viaHub;
  setStage(s);
  app::notify(trn((int)g_units.size(), "1 Smart Life device found", "%s Smart Life devices found"), true);
}

/// Does a step of signing in; false when there was nothing to do.
static bool pairStep() {
  String code;
  {
    Lock lock(g_mutex);
    std::swap(code, g_userCode);
    if (code.length() > 0) g_cancelled = false;
  }
  if (code.length() > 0) {
    startPairing(code);
    return true;
  }
  if (!g_login) return false;
  if (cancelled()) {
    stopPairing("");
    return true;
  }
  if (!passed(g_scanAt)) return false;
  g_scanAt = millis() + kScanMs;
  if (g_login->confirmed()) fetch();
  else if (passed(g_scanUntil)) stopPairing(tr("The QR code has expired"));
  return true;
}

/// Does a piece of work; false when there was nothing to do.
static bool work() {
  lights::Wish w;
  if (passed(g_wishAt) && lights::takeLifeWish(w)) {
    execute(w);
    g_wishAt = millis() + (w.light ? kDimMs : 0);
    return true;
  }
  if (!passed(g_wishAt)) return false;  // the next step of the slider follows shortly: do not start reading now
  if (pairStep()) return true;
  if (!g_open) {
    g_finder.close();
    return false;
  }
  find();
  std::vector<Lamp> lamps = lights::state().lamps;
  for (Unit& u : g_units) {
    if (!passed(u.dueAt)) continue;
    poll(u, std::any_of(lamps.begin(), lamps.end(), [&](const Lamp& l) { return l.shown && l.mac == u.at.id; }));
    return true;
  }
  return false;
}

static void lifeTask(void*) {
  while (true) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (!work()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(g_open || g_login ? 100 : 1000));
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
  tuya::useBigMemory();
  load();
  xTaskCreatePinnedToCore(lifeTask, "smartlife", 12288, nullptr, 1, &g_task, 0);
}

void wake() {
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void setOpen(bool open) {
  if (g_open.exchange(open) != open && open) wake();
}

void pair(const String& userCode) {
  {
    Lock lock(g_mutex);
    g_userCode = userCode;
    g_state.stage = Stage::Asking;
  }
  lights::version++;
  wake();
}

void cancel() {
  {
    Lock lock(g_mutex);
    g_cancelled = true;
    if (g_userCode.length() > 0) g_state.stage = Stage::Idle;  // the task had not started yet
    g_userCode = "";
  }
  wake();
}

}  // namespace smartlife
