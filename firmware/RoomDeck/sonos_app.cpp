#include "sonos_app.h"
#include "lights.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>
#include <time.h>

#include <algorithm>
#include <deque>

#include "art.h"
#include "config.h"
#include "faults.h"
#include "lang.h"

namespace app {

Versions versions;

static std::mutex g_mutex;
static State g_state;
static std::atomic<Page> g_page{Page::Now};
static TaskHandle_t g_task = nullptr;

Lock::Lock() { g_mutex.lock(); }
Lock::~Lock() { g_mutex.unlock(); }
const State& state() { return g_state; }

// How many upcoming tracks we show. More rows cost memory and drawing time.
static const int kQueueRows = 20;
static const size_t kMusicMax = 40;
static const char* const kSavedQueues = "file:///jffs/settings/savedqueues.rsq#";
static const char* const kTvTitle = "TV sound";

// After our own command we ignore the speaker for a moment, so that a slider or
// button does not jump back to the old value.
static const uint32_t kHoldMs = 2500;
static uint32_t g_holdPlay = 0;
static uint32_t g_holdMode = 0;
static uint32_t g_holdGroupVol = 0;
static uint32_t g_holdRoomVol = 0;
static uint32_t g_holdSeek = 0;
static uint32_t g_holdSleep = 0;

static bool holding(uint32_t until) { return (int32_t)(until - millis()) > 0; }

// ---------------------------------------------------------------------------
// Command queue
// ---------------------------------------------------------------------------

enum class CmdType : uint8_t {
  Play, Pause, Next, Previous, Seek, PlayMode, GroupVolume, GroupMute, RoomVolume,
  RoomMute, SleepTimer, StopAll,
  SelectGroup, SetGroup,
  QueuePlay, QueueMove, QueueRemove, QueueClear, PlayMusic, Bass, Treble, Loudness,
  AlarmEnable, AlarmDelete, AlarmCreate, NasTracks, SavedQueue
};

struct Cmd {
  CmdType type;
  int value = 0;
  int value2 = 0;
  String text;
  std::vector<String> list;
  sonos::SonosAlarm alarm;
  std::shared_ptr<std::vector<nas::Ref>> tracks;
};

static std::deque<Cmd> g_cmds;  // protected by g_mutex

/// Only call with g_mutex held. A newer position of the same slider replaces the
/// old one that has not been sent yet.
static void push(const Cmd& cmd) {
  bool merge = cmd.type == CmdType::GroupVolume || cmd.type == CmdType::RoomVolume ||
               cmd.type == CmdType::Seek || cmd.type == CmdType::PlayMode || cmd.type == CmdType::Bass ||
               cmd.type == CmdType::Treble || cmd.type == CmdType::RoomMute || cmd.type == CmdType::SleepTimer;
  if (merge) {
    for (size_t i = 0; i < g_cmds.size(); i++) {
      if (g_cmds[i].type == cmd.type && g_cmds[i].text == cmd.text) {
        g_cmds[i] = cmd;
        return;
      }
    }
  }
  if (g_cmds.size() < 30) g_cmds.push_back(cmd);
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

static void pushSimple(CmdType type, int value = 0, const String& text = String(), int value2 = 0) {
  Cmd c;
  c.type = type;
  c.value = value;
  c.value2 = value2;
  c.text = text;
  push(c);
}

/// Name of the active group, coordinator first. With g_mutex held.
static void updateGroupName() {
  String name;
  int count = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (size_t i = 0; i < g_state.rooms.size(); i++) {
      const Room& r = g_state.rooms[i];
      if (!r.active || r.coordinator != (pass == 0)) continue;
      if (count > 0) name += " + ";
      name += r.name;
      count++;
    }
  }
  g_state.groupName = name;
  g_state.activeCount = count;
}

static int livePosition() {
  int pos = g_state.position;
  if (g_state.playing) pos += (int)((millis() - g_state.positionAt) / 1000);
  return (g_state.duration > 0 && pos > g_state.duration) ? g_state.duration : pos;
}

void playPause() {
  Lock lock;
  int pos = livePosition();
  g_state.playing = !g_state.playing;
  g_state.position = pos;
  g_state.positionAt = millis();
  g_holdPlay = millis() + kHoldMs;
  pushSimple(g_state.playing ? CmdType::Play : CmdType::Pause);
  versions.now++;
}

void next() {
  Lock lock;
  pushSimple(CmdType::Next);
}

void previous() {
  Lock lock;
  pushSimple(CmdType::Previous);
}

void seek(int seconds) {
  Lock lock;
  if (g_state.duration <= 0) return;
  g_state.position = seconds;
  g_state.positionAt = millis();
  g_holdSeek = millis() + kHoldMs;
  pushSimple(CmdType::Seek, seconds);
  versions.now++;
}

static void pushPlayMode(sonos::PlayMode mode) {
  g_state.playMode = mode;
  g_holdMode = millis() + kHoldMs;
  pushSimple(CmdType::PlayMode, (int)mode.repeat, String(), mode.shuffle ? 1 : 0);
  versions.now++;
}

void toggleShuffle() {
  Lock lock;
  pushPlayMode(g_state.playMode.toggleShuffle());
}

void nextRepeat() {
  Lock lock;
  pushPlayMode(g_state.playMode.nextRepeat());
}

void setGroupVolume(int volume) {
  Lock lock;
  volume = constrain(volume, 0, 100);
  g_state.groupVolume = volume;
  // Every room gets exactly this volume.
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    if (g_state.rooms[i].active) g_state.rooms[i].volume = volume;
  }
  g_holdGroupVol = g_holdRoomVol = millis() + kHoldMs;
  pushSimple(CmdType::GroupVolume, volume);
  versions.volume++;
}

void toggleGroupMute() {
  Lock lock;
  g_state.groupMuted = !g_state.groupMuted;
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    if (g_state.rooms[i].active) g_state.rooms[i].muted = g_state.groupMuted;
  }
  g_holdGroupVol = g_holdRoomVol = millis() + kHoldMs;
  pushSimple(CmdType::GroupMute, g_state.groupMuted ? 1 : 0);
  versions.volume++;
}

void setRoomVolume(const String& uuid, int volume) {
  Lock lock;
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    if (g_state.rooms[i].uuid == uuid) g_state.rooms[i].volume = volume;
  }
  g_holdRoomVol = millis() + kHoldMs;
  pushSimple(CmdType::RoomVolume, volume, uuid);
  versions.volume++;
}

void toggleRoomMute(const String& uuid) {
  Lock lock;
  bool all = true;  // the group only counts as muted when every room is muted
  bool active = false;
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    Room& r = g_state.rooms[i];
    if (r.uuid == uuid) {
      r.muted = !r.muted;
      active = r.active;
      pushSimple(CmdType::RoomMute, r.muted ? 1 : 0, uuid);
    }
    if (r.active) all = all && r.muted;
  }
  g_holdRoomVol = millis() + kHoldMs;
  if (active) {
    g_state.groupMuted = all;
    g_holdGroupVol = millis() + kHoldMs;
  }
  versions.volume++;
}

void setSleepTimer(int minutes) {
  Lock lock;
  g_state.sleepLeft = minutes * 60;
  g_state.sleepAt = millis();
  g_holdSleep = millis() + kHoldMs;
  pushSimple(CmdType::SleepTimer, minutes * 60);
  versions.now++;
}

void stopAll() {
  Lock lock;
  if (!g_state.tv && g_state.playing) {
    g_state.position = livePosition();
    g_state.positionAt = millis();
    g_state.playing = false;
  }
  for (size_t i = 0; i < g_state.groups.size(); i++) {
    if (g_state.groups[i].title != tr(kTvTitle)) g_state.groups[i].playing = false;
  }
  g_holdPlay = millis() + kHoldMs;
  pushSimple(CmdType::StopAll);
  versions.now++;
  versions.rooms++;
}

void selectGroup(const String& uuid) {
  Lock lock;
  // Show it right away; the background task fills in the rest.
  for (size_t i = 0; i < g_state.groups.size(); i++) {
    Group& g = g_state.groups[i];
    if (g.uuid != uuid) {
      g.active = false;
      continue;
    }
    if (g.active) return;
    g.active = true;
    g_state.title = g.title;
    g_state.playing = g.playing;
    g_state.artist = "";
    g_state.album = "";
    g_state.tv = false;
    g_state.duration = 0;
    g_state.position = 0;
    g_state.positionAt = millis();
    g_state.sleepLeft = 0;
  }
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    Room& r = g_state.rooms[i];
    r.active = r.groupUuid == uuid;
    r.coordinator = r.uuid == uuid;
  }
  updateGroupName();
  pushSimple(CmdType::SelectGroup, 0, uuid);
  versions.rooms++;
  versions.now++;
}

void setGroup(const std::vector<String>& uuids) {
  Lock lock;
  if (uuids.empty()) return;
  Cmd c;
  c.type = CmdType::SetGroup;
  c.list = uuids;
  push(c);
  g_state.groupBusy = true;
  versions.rooms++;
}

void queuePlay(int number) {
  Lock lock;
  pushSimple(CmdType::QueuePlay, number);
}

void queueMove(int number, bool up) {
  Lock lock;
  std::vector<QueueItem>& q = g_state.queue;
  for (size_t i = 0; i < q.size(); i++) {
    if (q[i].number != number) continue;
    size_t j = up ? i - 1 : i + 1;
    if ((up && i == 0) || j >= q.size()) return;
    String title = q[i].title;
    std::swap(q[i], q[j]);
    std::swap(q[i].number, q[j].number);
    pushSimple(CmdType::QueueMove, number, title, up ? number - 1 : number + 2);
    versions.queue++;
    return;
  }
}

void queueRemove(int number) {
  Lock lock;
  std::vector<QueueItem>& q = g_state.queue;
  for (size_t i = 0; i < q.size(); i++) {
    if (q[i].number != number) continue;
    String title = q[i].title;
    q.erase(q.begin() + i);
    for (size_t j = i; j < q.size(); j++) q[j].number--;
    g_state.queueTotal--;
    pushSimple(CmdType::QueueRemove, number, title);
    versions.queue++;
    return;
  }
}

void queueClear() {
  Lock lock;
  g_state.queue.clear();
  g_state.queueTotal = 0;
  pushSimple(CmdType::QueueClear);
  versions.queue++;
}

void playMusic(int index) {
  Lock lock;
  pushSimple(CmdType::PlayMusic, index);
}

void playTracks(const std::vector<nas::Ref>& tracks, bool replace) {
  if (tracks.empty()) return;
  Cmd c;
  c.type = CmdType::NasTracks;
  c.value = replace ? 1 : 0;
  c.tracks = std::make_shared<std::vector<nas::Ref>>(tracks);
  Lock lock;
  push(c);
}

void playSavedQueue(const String& id, const String& title) {
  Cmd c;
  c.type = CmdType::SavedQueue;
  c.text = id;
  c.list.push_back(title);
  Lock lock;
  push(c);
}

void notify(const String& text, bool good) {
  Lock lock;
  g_state.notice = text;
  g_state.noticeGood = good;
  versions.notice++;
}

// Wifi job for the background task; protected by g_mutex. Separate from g_cmds,
// because that is emptied while there is no connection.
enum class WifiJob : uint8_t { None, Scan, Connect };
static WifiJob g_wifiJob = WifiJob::None;
static String g_newSsid, g_newPassword;
static String g_ssid, g_password;  // in use

void scanWifi() {
  Lock lock;
  if (g_wifiJob != WifiJob::None || g_state.wifiScanning) return;
  g_wifiJob = WifiJob::Scan;
  g_state.wifiScanning = true;
  versions.wifi++;
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void connectWifi(const String& name, const String& password) {
  Lock lock;
  g_wifiJob = WifiJob::Connect;
  g_newSsid = name;
  g_newPassword = password;
  g_state.wifiTrying = name;
  versions.wifi++;
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void setAlarmEnabled(const String& id, bool on) {
  Lock lock;
  for (size_t i = 0; i < g_state.alarms.size(); i++) {
    if (g_state.alarms[i].id == id) g_state.alarms[i].enabled = on;
  }
  pushSimple(CmdType::AlarmEnable, on ? 1 : 0, id);
  versions.alarms++;
}

void deleteAlarm(const String& id) {
  Lock lock;
  std::vector<Alarm>& a = g_state.alarms;
  for (size_t i = 0; i < a.size(); i++) {
    if (a[i].id != id) continue;
    a.erase(a.begin() + i);
    pushSimple(CmdType::AlarmDelete, 0, id);
    versions.alarms++;
    return;
  }
}

static Alarm shownAlarm(const sonos::SonosAlarm& s) {
  Alarm a;
  a.id = s.id;
  a.time = s.time();
  a.recurrence = s.recurrence;
  a.enabled = s.enabled;
  a.roomUuid = s.roomUuid;
  a.source = s.sourceTitle();
  a.volume = s.volume;
  return a;
}

static void sortAlarms(std::vector<Alarm>& list) {
  std::stable_sort(list.begin(), list.end(),
                   [](const Alarm& a, const Alarm& b) { return a.time.compareTo(b.time) < 0; });
}

void createAlarm(const sonos::SonosAlarm& alarm) {
  Cmd c;
  c.type = CmdType::AlarmCreate;
  c.alarm = alarm;
  if (c.alarm.programUri.length() == 0) {
    c.alarm.programUri = "x-rincon-buzzer:0";
    c.alarm.programMetaData = "";
  }
  Lock lock;
  g_state.alarms.push_back(shownAlarm(c.alarm));
  sortAlarms(g_state.alarms);
  push(c);
  versions.alarms++;
}

void setBass(int value) {
  Lock lock;
  g_state.sound.bass = value;
  pushSimple(CmdType::Bass, value);
}

void setTreble(int value) {
  Lock lock;
  g_state.sound.treble = value;
  pushSimple(CmdType::Treble, value);
}

void setLoudness(bool on) {
  Lock lock;
  g_state.sound.loudness = on;
  pushSimple(CmdType::Loudness, on ? 1 : 0);
}

// ---------------------------------------------------------------------------
// Background task. Everything below runs only in that task.
// ---------------------------------------------------------------------------

static sonos::SonosClient g_client;                 // coordinator of the active group
static std::vector<sonos::SonosGroup> g_groups;     // last topology we read
static sonos::SonosRoom g_coord;                    // active coordinator
static std::vector<sonos::MediaEntry> g_musicSrc;   // source of State::music
static std::vector<uint8_t> g_musicKind;            // 0 = play directly, 1 = through the queue, 2 = playlist
static String g_nowKey;
static String g_mediaTitle;
static size_t g_roomCursor = 0;
static int g_failures = 0;
static bool g_musicOk = false;

// The names used in Preferences ("kamer", "naam", ...) are Dutch for historical
// reasons. Do not change them: people would lose what they have saved.
// Next moment per item (0 = as soon as possible).
static uint32_t g_dueTransport = 0, g_duePosition = 0, g_dueMedia = 0, g_dueMode = 0, g_dueGroupVol = 0,
                g_dueMute = 0, g_dueTopology = 0, g_dueRoomVol = 0, g_dueRoomPlay = 0, g_dueQueue = 0,
                g_dueMusic = 0, g_dueSound = 0, g_dueSleep = 0, g_dueAlarms = 0, g_dueClock = 0;
static std::atomic<bool> g_pageChanged{false};

static bool due(uint32_t& at, uint32_t interval) {
  uint32_t now = millis();
  if (at != 0 && (int32_t)(now - at) < 0) return false;
  at = now + interval;
  if (at == 0) at = 1;
  return true;
}

static void report(const String& text) {
  Serial.println("Sonos: " + text);
  notify(text, false);
}

static bool check(bool ok, const sonos::SonosError& err) {
  if (ok) {
    g_failures = 0;
  } else if (err.httpStatus == 0) {
    g_failures++;  // no answer: speaker gone or moved
  }
  return ok;
}

static sonos::SonosClient clientFor(const String& host) {
  sonos::SonosClient c(host);
  c.setTimeoutMs(4000);
  return c;
}

static const sonos::SonosGroup* groupOf(const String& uuid) {
  for (size_t i = 0; i < g_groups.size(); i++) {
    for (size_t j = 0; j < g_groups[i].members.size(); j++) {
      if (g_groups[i].members[j].uuid == uuid) return &g_groups[i];
    }
  }
  return nullptr;
}

static bool roomByUuid(const String& uuid, sonos::SonosRoom& out) {
  const sonos::SonosGroup* g = groupOf(uuid);
  if (g == nullptr) return false;
  for (size_t j = 0; j < g->members.size(); j++) {
    if (g->members[j].uuid == uuid) {
      out = g->members[j];
      return true;
    }
  }
  return false;
}

/// Fetch everything of the previous group again.
static void resetGroupData() {
  g_nowKey = "";
  g_dueTransport = g_duePosition = g_dueMedia = g_dueMode = g_dueGroupVol = g_dueMute = g_dueQueue = g_dueSound = g_dueSleep = 0;
  g_holdPlay = g_holdMode = g_holdGroupVol = g_holdSeek = g_holdSleep = 0;
}

/// Converts g_groups to the rooms on the screen.
static void publishGroups() {
  const sonos::SonosGroup* active = groupOf(g_coord.uuid);
  if (active == nullptr && !g_groups.empty()) active = &g_groups[0];
  if (active == nullptr) return;
  if (active->coordinator.uuid != g_coord.uuid || g_client.host() != active->coordinator.host) {
    g_coord = active->coordinator;
    g_client.setHost(g_coord.host);
    resetGroupData();
    Preferences prefs;
    if (prefs.begin("sonos", false)) {
      if (prefs.getString("kamer", "") != g_coord.uuid) prefs.putString("kamer", g_coord.uuid);
      if (prefs.getString("host", "") != g_coord.host) prefs.putString("host", g_coord.host);
      prefs.end();
    }
  }
  std::vector<Room> rooms;
  for (size_t i = 0; i < g_groups.size(); i++) {
    for (size_t j = 0; j < g_groups[i].members.size(); j++) {
      const sonos::SonosRoom& m = g_groups[i].members[j];
      Room r;
      r.uuid = m.uuid;
      r.name = m.name;
      r.host = m.host;
      r.active = (&g_groups[i] == active);
      r.coordinator = (m.uuid == g_coord.uuid);
      r.groupUuid = g_groups[i].coordinator.uuid;
      rooms.push_back(r);
    }
  }
  std::vector<Group> list;
  for (size_t i = 0; i < g_groups.size(); i++) {
    Group g;
    g.uuid = g_groups[i].coordinator.uuid;
    g.name = g_groups[i].name();
    g.count = (int)g_groups[i].members.size();
    g.active = (&g_groups[i] == active);
    list.push_back(g);
  }
  // The group you control is on top.
  std::stable_partition(list.begin(), list.end(), [](const Group& g) { return g.active; });
  std::sort(rooms.begin(), rooms.end(),
            [](const Room& a, const Room& b) { return a.name.compareTo(b.name) < 0; });

  Lock lock;
  // Another group has just been chosen: the screen is ahead for a moment.
  for (size_t i = 0; i < g_cmds.size(); i++) {
    if (g_cmds[i].type == CmdType::SelectGroup) return;
  }
  bool changed = rooms.size() != g_state.rooms.size() || list.size() != g_state.groups.size();
  for (size_t i = 0; i < list.size(); i++) {
    for (size_t k = 0; k < g_state.groups.size(); k++) {
      const Group& o = g_state.groups[k];
      if (o.uuid != list[i].uuid) continue;
      list[i].playing = o.playing;
      list[i].title = o.title;
    }
    if (!changed) {
      const Group& o = g_state.groups[i];
      changed = o.uuid != list[i].uuid || o.name != list[i].name || o.active != list[i].active;
    }
  }
  for (size_t i = 0; i < rooms.size(); i++) {
    for (size_t k = 0; k < g_state.rooms.size(); k++) {
      if (g_state.rooms[k].uuid == rooms[i].uuid) {
        rooms[i].volume = g_state.rooms[k].volume;
        rooms[i].muted = g_state.rooms[k].muted;
      }
    }
    if (!changed) {
      const Room& o = g_state.rooms[i];
      changed = o.uuid != rooms[i].uuid || o.name != rooms[i].name || o.active != rooms[i].active ||
                o.coordinator != rooms[i].coordinator || o.groupUuid != rooms[i].groupUuid;
    }
  }
  g_state.rooms = rooms;
  g_state.groups = list;
  if (changed) {
    updateGroupName();
    versions.rooms++;
    versions.link++;
  }
}

static bool loadGroups() {
  std::vector<sonos::SonosGroup> groups;
  sonos::SonosError err;
  if (!check(g_client.getGroups(groups, &err), err) || groups.empty()) return false;
  g_groups = groups;
  publishGroups();
  return true;
}

/// First connection: the last used speaker, otherwise search the network.
static bool connectSonos() {
  String savedRoom, savedHost;
  {
    Preferences prefs;
    if (prefs.begin("sonos", false)) {
      savedRoom = prefs.getString("kamer", "");
      savedHost = prefs.getString("host", "");
      prefs.end();
    }
  }
  std::vector<sonos::SonosGroup> groups;
  bool ok = false;
  if (savedHost.length() > 0) {
    sonos::SonosClient c = clientFor(savedHost);
    c.setTimeoutMs(2000);
    ok = c.getGroups(groups) && !groups.empty();
  }
  if (!ok) {
    sonos::SonosError err;
    ok = sonos::SonosClient::discoverGroups(groups, nullptr, &err, 1500) && !groups.empty();
    if (!ok) {
      Serial.println("Sonos: " + (err.none() ? String("no speaker found") : err.message));
      return false;
    }
  }
  g_groups = groups;
  g_client.setTimeoutMs(4000);
  g_client.setHost("");
  g_coord = sonos::SonosRoom();
  if (groupOf(savedRoom) != nullptr) {
    g_coord.uuid = savedRoom;
  } else {
    // No choice stored yet: take a group that is playing now.
    for (size_t i = 0; i < g_groups.size(); i++) {
      String st;
      if (clientFor(g_groups[i].coordinator.host).getTransportInfo(st) && st == "PLAYING") {
        g_coord.uuid = g_groups[i].coordinator.uuid;
        break;
      }
    }
  }
  publishGroups();
  g_failures = 0;
  g_dueTopology = millis() + 8000;
  g_dueMusic = 0;
  g_musicOk = false;
  Lock lock;
  g_state.sonos = true;
  versions.link++;
  versions.now++;
  return true;
}

// ---- Refreshing ----

static void pollTransport() {
  String st;
  sonos::SonosError err;
  if (!check(g_client.getTransportInfo(st, &err), err)) return;
  bool playing = (st == "PLAYING" || st == "TRANSITIONING");
  Lock lock;
  if (holding(g_holdPlay) || g_state.playing == playing) return;
  g_state.position = livePosition();
  g_state.positionAt = millis();
  g_state.playing = playing;
  versions.now++;
}

static void pollPosition() {
  String meta, rel, dur;
  int track = 0;
  sonos::SonosError err;
  if (!check(g_client.getPositionInfo(meta, rel, dur, track, &err), err)) return;
  String base = "http://" + g_client.host() + ":" + String(sonos::kSonosPort) + "/";
  sonos::NowPlaying np =
      sonos::NowPlaying::parse("", meta, rel, dur, base, String(track), "", "", false);
  int pos = np.positionSeconds();
  int length = np.durationSeconds();

  String key = np.title + "|" + np.artist + "|" + np.album + "|" + String(length) + "|" + String(track);
  bool changed = key != g_nowKey;
  if (changed) {
    g_nowKey = key;
    g_dueMedia = 0;
    artSetMain(np.hasArtUrl ? np.artUrl : String());
    if (g_page == Page::Queue) g_dueQueue = 0;
  }
  Lock lock;
  if (changed) {
    g_state.title = np.title;
    g_state.artist = np.artist;
    g_state.album = np.album;
    g_state.duration = length;
    g_state.track = track;
  }
  // Only adjust when our own counter is really off, otherwise it jumps.
  if (!holding(g_holdSeek)) {
    int diff = pos - livePosition();
    if (changed || diff > 1 || diff < -1) {
      g_state.position = pos;
      g_state.positionAt = millis();
      changed = true;
    }
  }
  if (changed) versions.now++;
}

/// Source of the music: queue, radio station or TV.
static void pollMedia() {
  String uri, title;
  sonos::SonosError err;
  if (!check(g_client.getMediaTitle(uri, title, &err), err)) return;
  bool queue = uri.startsWith("x-rincon-queue");
  bool tv = uri.startsWith("x-sonos-htastream");
  g_mediaTitle = tv ? String(tr(kTvTitle)) : title;
  Lock lock;
  bool changed = g_state.fromQueue != queue || g_state.tv != tv;
  g_state.fromQueue = queue;
  if (g_state.tv != tv) versions.rooms++;
  g_state.tv = tv;
  if (!queue && g_mediaTitle.length() > 0) {
    if (g_state.title.length() == 0) {
      g_state.title = g_mediaTitle;
      changed = true;
    } else if (g_state.artist.length() == 0 && g_state.title != g_mediaTitle) {
      g_state.artist = g_mediaTitle;
      changed = true;
    }
  }
  if (changed) {
    versions.now++;
    if (g_page == Page::Queue) g_dueQueue = 0;
  }
}

static void pollMode() {
  sonos::PlayMode mode;
  sonos::SonosError err;
  if (!check(g_client.getTransportSettings(mode, &err), err)) return;
  Lock lock;
  if (holding(g_holdMode) || g_state.playMode == mode) return;
  g_state.playMode = mode;
  versions.now++;
}

static void pollGroupVolume() {
  int v = 0;
  sonos::SonosError err;
  if (!check(g_client.groupVolume(v, &err), err)) return;
  Lock lock;
  if (holding(g_holdGroupVol) || g_state.groupVolume == v) return;
  g_state.groupVolume = v;
  versions.volume++;
}

static void pollGroupMute() {
  bool m = false;
  sonos::SonosError err;
  if (!check(g_client.groupMuted(m, &err), err)) return;
  Lock lock;
  if (holding(g_holdGroupVol) || g_state.groupMuted == m) return;
  g_state.groupMuted = m;
  versions.volume++;
}

static void pollSleepTimer() {
  int left = 0;
  sonos::SonosError err;
  if (!check(g_client.getRemainingSleepTimerDuration(left, &err), err)) return;
  Lock lock;
  if (holding(g_holdSleep)) return;
  int shown = g_state.sleepLeft;
  if (shown > 0) shown -= (int)((millis() - g_state.sleepAt) / 1000);
  int diff = left - shown;
  if (left == g_state.sleepLeft || ((left > 0) == (shown > 0) && diff >= -2 && diff <= 2)) return;
  g_state.sleepLeft = left;
  g_state.sleepAt = millis();
  versions.now++;
}

/// Reads volume and mute of one room at a time, so commands can go in between.
static void pollRoomVolume() {
  String uuid, host;
  size_t count = 0;
  {
    Lock lock;
    count = g_state.rooms.size();
    if (count == 0) return;
    g_roomCursor = (g_roomCursor + 1) % count;
    uuid = g_state.rooms[g_roomCursor].uuid;
    host = g_state.rooms[g_roomCursor].host;
  }
  int v = 0;
  bool muted = false;
  sonos::SonosClient c = clientFor(host);
  if (!c.volume(v) || !c.muted(muted)) return;
  Lock lock;
  if (holding(g_holdRoomVol)) return;
  for (size_t i = 0; i < g_state.rooms.size(); i++) {
    Room& r = g_state.rooms[i];
    if (r.uuid != uuid || (r.volume == v && r.muted == muted)) continue;
    r.volume = v;
    r.muted = muted;
    versions.volume++;
  }
}

/// Checks what the other groups are playing, one group at a time.
static void pollOtherGroup() {
  static size_t cursor = 0;
  if (g_groups.size() < 2) return;
  cursor = (cursor + 1) % g_groups.size();
  if (g_groups[cursor].coordinator.uuid == g_coord.uuid) cursor = (cursor + 1) % g_groups.size();
  const sonos::SonosRoom& coord = g_groups[cursor].coordinator;
  sonos::SonosClient c = clientFor(coord.host);
  String st, meta, rel, dur;
  int track = 0;
  if (!c.getTransportInfo(st)) return;
  bool playing = (st == "PLAYING" || st == "TRANSITIONING");
  String title;
  if (c.getPositionInfo(meta, rel, dur, track)) {
    title = sonos::NowPlaying::parse("", meta, rel, dur, "", "", "", "", false).title;
  }
  if (title.length() == 0 && playing) {
    String uri;
    c.getMediaTitle(uri, title);
    if (uri.startsWith("x-sonos-htastream")) title = tr(kTvTitle);
  }
  Lock lock;
  if (holding(g_holdPlay)) return;  // everything was just stopped
  for (size_t i = 0; i < g_state.groups.size(); i++) {
    Group& g = g_state.groups[i];
    if (g.uuid != coord.uuid || (g.playing == playing && g.title == title)) continue;
    g.playing = playing;
    g.title = title;
    versions.rooms++;
  }
}

static String absoluteArt(const String& art) {
  if (art.length() == 0 || art.indexOf("://") >= 0) return art;
  return "http://" + g_client.host() + ":" + String(sonos::kSonosPort) + (art[0] == '/' ? "" : "/") + art;
}

static String queueTitle(const sonos::MediaEntry& e) { return e.title.length() ? e.title : String(tr("Track")); }

static void pollQueue() {
  int start = 0;
  {
    Lock lock;
    start = (g_state.fromQueue && g_state.track > 0) ? g_state.track : 0;
  }
  sonos::QueuePage page;
  sonos::SonosError err;
  if (!check(g_client.queue(page, &err, start, kQueueRows), err)) return;
  std::vector<QueueItem> items;
  for (size_t i = 0; i < page.entries.size(); i++) {
    QueueItem q;
    q.number = start + (int)i + 1;
    q.title = queueTitle(page.entries[i]);
    q.artist = page.entries[i].artist;
    if (page.entries[i].hasAlbumArt) q.art = absoluteArt(page.entries[i].albumArtUri);
    items.push_back(q);
  }
  int total = page.total - start;
  if (total < 0) total = 0;
  Lock lock;
  for (size_t i = 0; i < g_cmds.size(); i++) {
    CmdType t = g_cmds[i].type;
    if (t == CmdType::QueueMove || t == CmdType::QueueRemove || t == CmdType::QueueClear) return;
  }
  bool changed = !g_state.queueLoaded || total != g_state.queueTotal || items.size() != g_state.queue.size();
  for (size_t i = 0; !changed && i < items.size(); i++) {
    const QueueItem& o = g_state.queue[i];
    changed = o.number != items[i].number || o.title != items[i].title || o.artist != items[i].artist ||
              o.art != items[i].art;
  }
  if (!changed) return;
  g_state.queue = items;
  g_state.queueTotal = total;
  g_state.queueLoaded = true;
  versions.queue++;
}

static void pollMusic() {
  std::vector<sonos::MediaEntry> favs, lists;
  sonos::SonosError err;
  bool ok = check(g_client.favorites(favs, &err), err);
  sonos::SonosError err2;
  ok = check(g_client.savedPlaylists(lists, &err2), err2) || ok;
  if (!ok) {
    g_dueMusic = millis() + 10000;
    return;
  }
  g_musicOk = true;
  std::vector<sonos::MediaEntry> src;
  std::vector<uint8_t> kinds;
  std::vector<MusicItem> items;
  for (size_t i = 0; i < favs.size() && items.size() < kMusicMax; i++) {
    const sonos::MediaEntry& f = favs[i];
    if (!f.hasResUrl || f.resUrl.length() == 0) continue;
    MusicItem m;
    uint8_t kind = 0;
    if (f.resUrl.startsWith("x-rincon-cpcontainer") || f.resUrl.startsWith("x-rincon-playlist") ||
        f.resUrl.startsWith("file:///jffs")) {
      kind = 1;
    }
    bool radio = f.resUrl.startsWith("x-sonosapi-stream") || f.resUrl.startsWith("x-sonosapi-radio") ||
                 f.resUrl.startsWith("x-sonosapi-hls:") || f.resUrl.startsWith("x-rincon-mp3radio") ||
                 f.resUrl.startsWith("aac:") || f.resUrl.startsWith("hls-radio");
    m.type = radio ? "Radio" : "Favorite";
    m.title = f.title.length() ? f.title : String("Naamloos");
    m.sub = sonos::xmlChildText(f.rawDidl, "description");
    if (m.sub.length() == 0) m.sub = f.artist;
    if (f.hasAlbumArt) m.art = absoluteArt(f.albumArtUri);
    src.push_back(f);
    kinds.push_back(kind);
    items.push_back(m);
  }
  for (size_t i = 0; i < lists.size() && items.size() < kMusicMax; i++) {
    const sonos::MediaEntry& p = lists[i];
    if (!p.hasResUrl) continue;
    MusicItem m;
    m.type = "Playlist";
    m.title = p.title;
    m.sub = p.childCount >= 0 ? String(p.childCount) + " nummers" : String("Afspeellijst");
    m.playlist = true;
    m.id = p.id;
    m.uri = p.resUrl;
    if (p.hasAlbumArt) m.art = absoluteArt(p.albumArtUri);
    src.push_back(p);
    kinds.push_back(2);
    items.push_back(m);
  }
  Lock lock;
  bool changed = !g_state.musicLoaded || items.size() != g_state.music.size();
  for (size_t i = 0; !changed && i < items.size(); i++) {
    changed = items[i].title != g_state.music[i].title || items[i].art != g_state.music[i].art ||
              items[i].uri != g_state.music[i].uri;
  }
  // A card that was just tapped still points to the old list: wait a moment.
  for (size_t i = 0; i < g_cmds.size(); i++) {
    if (g_cmds[i].type == CmdType::PlayMusic && changed) return;
  }
  g_musicSrc.swap(src);
  g_musicKind.swap(kinds);
  if (!changed) return;
  g_state.music = items;
  g_state.musicLoaded = true;
  versions.music++;
}

static void pollAlarms() {
  std::vector<sonos::SonosAlarm> list;
  sonos::SonosError err;
  if (!check(g_client.listAlarms(list, &err), err)) return;
  std::vector<Alarm> items;
  for (size_t i = 0; i < list.size(); i++) items.push_back(shownAlarm(list[i]));
  sortAlarms(items);
  Lock lock;
  for (size_t i = 0; i < g_cmds.size(); i++) {
    CmdType t = g_cmds[i].type;
    if (t == CmdType::AlarmEnable || t == CmdType::AlarmDelete || t == CmdType::AlarmCreate) return;
  }
  bool changed = !g_state.alarmsLoaded || items.size() != g_state.alarms.size();
  for (size_t i = 0; !changed && i < items.size(); i++) {
    const Alarm& o = g_state.alarms[i];
    const Alarm& n = items[i];
    changed = o.id != n.id || o.time != n.time || o.recurrence != n.recurrence || o.enabled != n.enabled ||
              o.roomUuid != n.roomUuid || o.source != n.source || o.volume != n.volume;
  }
  if (!changed) return;
  g_state.alarms = items;
  g_state.alarmsLoaded = true;
  versions.alarms++;
}

/// Takes over the time zone of Sonos, daylight saving time included, so nobody
/// has to set one.
static void pollClock() {
  int offset = 0;
  if (!g_client.timeOffset(offset)) return;
  char zone[20];
  int minutes = abs(offset) / 60;
  snprintf(zone, sizeof(zone), "LOC%s%d:%02d", offset > 0 ? "-" : "", minutes / 60, minutes % 60);
  setenv("TZ", zone, 1);
  tzset();
  Lock lock;
  g_state.clockReady = true;
}

static void pollSound() {
  sonos::Sound s;
  sonos::SonosError err;
  if (!check(g_client.sound(s, &err), err)) return;
  Lock lock;
  g_state.sound = s;
  versions.sound++;
}

/// Does at most one request. Returns false when there was nothing to do.
static bool pollOne() {
  Page page = g_page;
  if (g_pageChanged.exchange(false)) {
    if (page == Page::Queue) g_dueQueue = 0;
    if (page == Page::Settings) g_dueSound = 0;
    if (page == Page::Volume) g_dueRoomVol = 0;
    if (page == Page::Now) g_dueSleep = 0;
    if (page == Page::Alarms) g_dueAlarms = 0, g_dueClock = 0;
    if (page == Page::Rooms || page == Page::Groups) g_dueRoomPlay = 0;
  }
  bool sleep = page == Page::Sleep;
  bool rooms = page == Page::Volume;
  if (due(g_dueTransport, sleep ? 3000 : 1000)) { pollTransport(); return true; }
  if (due(g_duePosition, sleep ? 3000 : 1000)) { pollPosition(); return true; }
  if (due(g_dueMedia, 15000)) { pollMedia(); return true; }
  if (page == Page::Queue && due(g_dueQueue, 10000)) { pollQueue(); return true; }
  if (!sleep && due(g_dueGroupVol, 2000)) { pollGroupVolume(); return true; }
  if (rooms && due(g_dueRoomVol, 500)) { pollRoomVolume(); return true; }
  if (!sleep && due(g_dueMode, 4000)) { pollMode(); return true; }
  if ((page == Page::Volume || page == Page::Now) && due(g_dueMute, 3000)) { pollGroupMute(); return true; }
  if (page == Page::Now && due(g_dueSleep, 10000)) { pollSleepTimer(); return true; }
  if (due(g_dueTopology, page == Page::Rooms || page == Page::Groups ? 4000 : 10000)) { loadGroups(); return true; }
  if ((page == Page::Rooms || page == Page::Groups) && due(g_dueRoomPlay, 1500)) { pollOtherGroup(); return true; }
  if (page == Page::Alarms && due(g_dueAlarms, 15000)) { pollAlarms(); return true; }
  if (due(g_dueClock, 1800000)) { pollClock(); return true; }
  if (page == Page::Settings && due(g_dueSound, 15000)) { pollSound(); return true; }
  if (!sleep && (page == Page::Music || !g_musicOk) && due(g_dueMusic, 60000)) { pollMusic(); return true; }
  return false;
}

// ---- Tracks from the NAS ----

// Sonos accepts tracks one by one. The first one plays at once; the rest goes in
// between the other commands, so the buttons keep responding.
static std::vector<nas::Ref> g_feed;
static size_t g_feedAt = 0;
static size_t g_feedAdded = 0;
static bool g_feedTell = false;  // report afterwards how many were added to the queue
static String g_feedHost;

static bool feeding() { return g_feedAt < g_feed.size(); }

static void stopFeed() {
  std::vector<nas::Ref>().swap(g_feed);
  g_feedAt = 0;
}

static bool addTrack(const nas::Ref& ref, sonos::SonosError* err) {
  const nas::Item& t = ref.item();
  sonos::MediaEntry m;
  m.title = t.title;
  m.artist = t.artist;
  m.album = t.album;
  m.hasResUrl = true;
  m.resUrl = nas::streamUrl(t.id);
  const char* album = t.albumId[0] != 0 ? t.albumId : ref.list->album.c_str();
  m.hasAlbumArt = album[0] != 0;
  if (m.hasAlbumArt) m.albumArtUri = nas::artUrl(album);
  return clientFor(g_feedHost).addUriToQueue(m, err);
}

static void feedOne() {
  sonos::SonosError err;
  if (!check(addTrack(g_feed[g_feedAt], &err), err)) {
    report(trf("Queue incomplete: %s", err.none() ? String(tr("could not add the track")) : err.message));
    stopFeed();
    g_dueQueue = 0;
    return;
  }
  g_feedAt++;
  g_feedAdded++;
  if (feeding()) return;
  if (g_feedTell) {
    notify(trn((int)g_feedAdded, "1 track added to the queue", "%s tracks added to the queue"), true);
  }
  stopFeed();
  g_dueQueue = 0;
}

static bool startTracks(const Cmd& c, sonos::SonosError* err) {
  if (c.value == 0) {
    if (!feeding() || g_feedHost != g_client.host()) {
      stopFeed();
      g_feedAdded = 0;
    }
    g_feedHost = g_client.host();
    g_feedTell = true;
    g_feed.insert(g_feed.end(), c.tracks->begin(), c.tracks->end());
    return true;
  }
  stopFeed();
  g_feedHost = g_client.host();
  if (!g_client.clearQueue(err)) return false;
  if (!addTrack((*c.tracks)[0], err)) return false;
  if (!g_client.setAvTransportUri("x-rincon-queue:" + g_coord.uuid + "#0", "", err)) return false;
  if (!g_client.seekTrack(1, err)) return false;
  if (!g_client.play(err)) return false;
  g_feed = *c.tracks;
  g_feedAt = g_feedAdded = 1;
  g_feedTell = false;
  if (!feeding()) stopFeed();
  return true;
}

// ---- Executing commands ----

/// Waits until the speakers report the new group themselves (6 seconds at most).
static bool waitForGroup(const std::vector<String>& target) {
  uint32_t start = millis();
  while (millis() - start < 6000) {
    vTaskDelay(pdMS_TO_TICKS(350));
    if (!loadGroups()) continue;
    const sonos::SonosGroup* g = groupOf(g_coord.uuid);
    if (g == nullptr || g->members.size() != target.size()) continue;
    bool same = true;
    for (size_t i = 0; i < g->members.size(); i++) {
      same = same && std::find(target.begin(), target.end(), g->members[i].uuid) != target.end();
    }
    if (same) return true;
  }
  return false;
}

static bool leaveRoom(const String& uuid, sonos::SonosError* err) {
  sonos::SonosRoom room;
  if (!roomByUuid(uuid, room)) return true;
  const sonos::SonosGroup* g = groupOf(uuid);
  if (g == nullptr || g->members.size() < 2) return true;
  if (g->coordinator.uuid != uuid) return clientFor(room.host).leave(err);
  // The coordinator first hands the music over to another room.
  sonos::SonosRoom heir;
  for (size_t i = 0; i < g->members.size(); i++) {
    if (g->members[i].uuid != uuid) {
      heir = g->members[i];
      break;
    }
  }
  if (!clientFor(room.host).delegate(heir, err)) return false;
  if (g_coord.uuid == uuid) g_coord.uuid = heir.uuid;
  return true;
}

/// Waits until uuid is a coordinator itself (4 seconds at most).
static bool waitForCoordinator(const String& uuid) {
  uint32_t start = millis();
  while (millis() - start < 4000) {
    vTaskDelay(pdMS_TO_TICKS(300));
    if (!loadGroups()) continue;
    const sonos::SonosGroup* g = groupOf(uuid);
    if (g != nullptr && g->coordinator.uuid == uuid) return true;
  }
  return false;
}

/// Sets every room of the group to the same volume. Sonos itself would keep the
/// differences between the rooms.
static bool setEveryVolume(int volume, sonos::SonosError* err) {
  const sonos::SonosGroup* g = groupOf(g_coord.uuid);
  if (g == nullptr) return g_client.setGroupVolume(volume, err);
  bool any = false, unreachable = false;
  for (size_t i = 0; i < g->members.size(); i++) {
    sonos::SonosError e;
    if (clientFor(g->members[i].host).setVolume(volume, &e)) {
      any = true;
      continue;
    }
    // A speaker with a fixed volume refuses; the others still count.
    unreachable = unreachable || e.upnpCode < 0;
    *err = e;
  }
  return any && !unreachable;
}

/// Sets these rooms to one volume. A speaker that refuses does not stop the grouping.
static void levelRooms(const std::vector<String>& uuids, int level) {
  for (size_t i = 0; i < uuids.size(); i++) {
    sonos::SonosRoom room;
    if (!roomByUuid(uuids[i], room) || !clientFor(room.host).setVolume(level)) continue;
    Lock lock;
    for (size_t k = 0; k < g_state.rooms.size(); k++) {
      if (g_state.rooms[k].uuid == uuids[i]) g_state.rooms[k].volume = level;
    }
    versions.volume++;
  }
}

/// Makes a group of exactly the rooms in target.
static bool applyGroup(const std::vector<String>& target, sonos::SonosError* err) {
  sonos::SonosRoom main;
  auto wanted = [&](const String& uuid) { return std::find(target.begin(), target.end(), uuid) != target.end(); };
  // The volume of the room the music comes from; added rooms get the same.
  int level = -1;
  if (roomByUuid(g_coord.uuid, main) && !clientFor(main.host).volume(level)) level = -1;
  if (!wanted(g_coord.uuid)) {
    // The current coordinator no longer takes part.
    const sonos::SonosGroup* current = groupOf(g_coord.uuid);
    if (current == nullptr) return false;
    sonos::SonosGroup old = *current;
    bool moveMusic;
    {
      Lock lock;
      moveMusic = g_state.playing && !g_state.tv;
    }
    sonos::SonosRoom heir;
    if (moveMusic) {
      // As in the Sonos app: the music moves along to the new rooms.
      if (!roomByUuid(target[0], heir)) return false;
      bool member = false;
      for (size_t i = 0; i < old.members.size(); i++) {
        if (!wanted(old.members[i].uuid)) continue;
        heir = old.members[i];
        member = true;
        break;
      }
      if (member) {
        if (!clientFor(heir.host).volume(level)) level = -1;
      } else {
        // Before it joins, so it never starts too loud.
        if (level >= 0) clientFor(heir.host).setVolume(level);
        if (!clientFor(heir.host).join(old.coordinator, err)) return false;
        uint32_t start = millis();
        while (!member && millis() - start < 4000) {
          vTaskDelay(pdMS_TO_TICKS(300));
          if (!loadGroups()) continue;
          const sonos::SonosGroup* g = groupOf(heir.uuid);
          member = g != nullptr && g->coordinator.uuid == old.coordinator.uuid;
        }
        if (!member) return false;
      }
      if (!clientFor(old.coordinator.host).delegate(heir, err)) return false;
    } else {
      // TV sound cannot move and silence need not: start separately. The old
      // coordinator simply keeps playing, its other rooms are released.
      for (size_t i = 0; i < old.members.size(); i++) {
        const sonos::SonosRoom& m = old.members[i];
        if (m.uuid != old.coordinator.uuid && !clientFor(m.host).leave(err)) return false;
      }
      if (!roomByUuid(target[0], heir)) return false;
      // A chosen room that is already playing music becomes the source.
      for (size_t i = 0; i < target.size(); i++) {
        const sonos::SonosGroup* g = groupOf(target[i]);
        if (g == nullptr || g->coordinator.uuid != target[i]) continue;
        Lock lock;
        for (size_t k = 0; k < g_state.groups.size(); k++) {
          if (g_state.groups[k].uuid == target[i] && g_state.groups[k].playing) heir = g->coordinator;
        }
      }
      const sonos::SonosGroup* g = groupOf(heir.uuid);
      if (g != nullptr && g->coordinator.uuid != heir.uuid && g->coordinator.uuid != old.coordinator.uuid &&
          !clientFor(heir.host).leave(err))
        return false;
      if (!clientFor(heir.host).volume(level)) level = -1;
    }
    if (!waitForCoordinator(heir.uuid)) return false;
    g_coord.uuid = heir.uuid;
    publishGroups();
  }
  const sonos::SonosGroup* found = groupOf(g_coord.uuid);
  if (found == nullptr) return false;
  sonos::SonosGroup active = *found;
  for (size_t i = 0; i < active.members.size(); i++) {
    const sonos::SonosRoom& m = active.members[i];
    if (!wanted(m.uuid) && m.uuid != g_coord.uuid && !clientFor(m.host).leave(err)) return false;
  }
  // With a new room in the group, all rooms start at the same volume.
  bool added = false;
  for (size_t i = 0; i < target.size(); i++) {
    bool member = false;
    for (size_t j = 0; j < active.members.size(); j++) member = member || active.members[j].uuid == target[i];
    added = added || !member;
  }
  if (added && level >= 0) levelRooms(target, level);
  for (size_t i = 0; i < target.size(); i++) {
    bool member = false;
    for (size_t j = 0; j < active.members.size(); j++) member = member || active.members[j].uuid == target[i];
    sonos::SonosRoom room;
    if (member || !roomByUuid(target[i], room)) continue;
    if (!clientFor(room.host).join(g_coord, err)) return false;
  }
  return true;
}

/// Pauses every group that plays music; TV sound is left alone.
static bool stopEverything(sonos::SonosError* err) {
  bool ok = true;
  for (size_t i = 0; i < g_groups.size(); i++) {
    sonos::SonosClient c = clientFor(g_groups[i].coordinator.host);
    sonos::SonosError e;
    bool paused = false;
    if (c.pauseMusic(paused, &e)) continue;
    // Some live streams do not know pause.
    if (e.upnpCode == 701 && c.stop(&e)) continue;
    ok = false;
    *err = e;
  }
  return ok;
}

/// Reads the alarm again first, so everything that was changed in the Sonos app
/// in the meantime is kept.
static bool enableAlarm(const String& id, bool on, sonos::SonosError* err) {
  std::vector<sonos::SonosAlarm> list;
  if (!g_client.listAlarms(list, err)) return false;
  for (size_t i = 0; i < list.size(); i++) {
    if (list[i].id == id) return g_client.updateAlarm(list[i].withEnabled(on), err);
  }
  err->message = tr("This alarm no longer exists");
  return false;
}

/// Moves or removes a track in the queue. Sonos refuses when the queue has
/// changed in the meantime (fast taps, an app adding tracks). So we first check
/// that the track is still in its place, with the latest version number; if Sonos
/// still refuses, we try once more without a version number.
static bool editQueue(const Cmd& c, sonos::SonosError* err) {
  sonos::QueuePage page;
  if (!g_client.queue(page, err, c.value - 1, 1)) return false;
  if (page.entries.empty() || queueTitle(page.entries[0]) != c.text) {
    err->message = tr("The queue has changed. Please try again.");
    return false;
  }
  for (int attempt = 0; attempt < 2; attempt++) {
    String version = attempt == 0 ? page.updateId : String("0");
    *err = sonos::SonosError();
    bool ok = c.type == CmdType::QueueMove ? g_client.reorderQueue(c.value, c.value2, version, err)
                                           : g_client.removeFromQueue(c.value, version, err);
    if (ok) return true;
    if (err->httpStatus == 0) return false;  // no answer: do not repeat blindly
  }
  err->message = tr("Could not change the queue. Please try again.");
  return false;
}

static void execute(const Cmd& c) {
  sonos::SonosError err;
  bool ok = true;
  switch (c.type) {
    case CmdType::Play:
      ok = g_client.play(&err);
      break;
    case CmdType::Pause:
      ok = g_client.pause(&err);
      // Some live streams do not know pause.
      if (!ok && err.upnpCode == 701) ok = g_client.stop(&err);
      break;
    case CmdType::Next:
      ok = g_client.next(&err);
      g_duePosition = 0;
      break;
    case CmdType::Previous:
      ok = g_client.previous(&err);
      g_duePosition = 0;
      break;
    case CmdType::Seek:
      ok = g_client.seekTime(c.value, &err);
      break;
    case CmdType::PlayMode: {
      sonos::PlayMode mode;
      mode.repeat = (sonos::LoopMode)c.value;
      mode.shuffle = c.value2 != 0;
      ok = g_client.setPlayMode(mode, &err);
      if (g_page == Page::Queue) g_dueQueue = 0;
      break;
    }
    case CmdType::GroupVolume:
      ok = setEveryVolume(c.value, &err);
      g_dueRoomVol = 0;
      break;
    case CmdType::GroupMute:
      ok = g_client.setGroupMuted(c.value != 0, &err);
      break;
    case CmdType::RoomVolume: {
      sonos::SonosRoom room;
      if (roomByUuid(c.text, room)) ok = clientFor(room.host).setVolume(c.value, &err);
      break;
    }
    case CmdType::RoomMute: {
      sonos::SonosRoom room;
      if (roomByUuid(c.text, room)) ok = clientFor(room.host).setMuted(c.value != 0, &err);
      break;
    }
    case CmdType::SleepTimer:
      ok = c.value > 0 ? g_client.setSleepTimer(c.value, &err) : g_client.clearSleepTimer(&err);
      break;
    case CmdType::StopAll:
      ok = stopEverything(&err);
      g_dueTransport = g_dueRoomPlay = 0;
      break;
    case CmdType::SelectGroup:
      if (groupOf(c.text) != nullptr) {
        g_coord.uuid = c.text;
        publishGroups();
      }
      break;
    case CmdType::SetGroup: {
      String before = g_client.host();
      ok = applyGroup(c.list, &err);
      // When the music moves, the queue moves along.
      if (g_feedHost == before) g_feedHost = g_client.host();
      if (ok && !waitForGroup(c.list)) {
        ok = false;
        err.message = tr("Not every speaker confirmed the group");
      }
      if (!ok) loadGroups();
      g_dueTopology = millis() + 2000;
      g_dueGroupVol = 0;
      Lock lock;
      g_state.groupBusy = false;
      versions.rooms++;
      break;
    }
    case CmdType::QueuePlay:
      ok = g_client.playQueueTrack(g_coord, c.value, &err);
      g_dueTransport = g_duePosition = g_dueMedia = 0;
      break;
    case CmdType::QueueMove:
      ok = editQueue(c, &err);
      pollQueue();
      break;
    case CmdType::QueueRemove:
      ok = editQueue(c, &err);
      pollQueue();
      break;
    case CmdType::NasTracks:
      ok = startTracks(c, &err);
      g_dueTransport = g_duePosition = g_dueMedia = 0;
      break;
    case CmdType::QueueClear:
      stopFeed();
      ok = g_client.clearQueue(&err);
      g_dueTransport = g_duePosition = g_dueQueue = 0;
      break;
    case CmdType::PlayMusic: {
      if (c.value < 0 || c.value >= (int)g_musicSrc.size()) break;
      const sonos::MediaEntry& m = g_musicSrc[c.value];
      stopFeed();
      if (g_musicKind[c.value] == 0) {
        ok = g_client.playFavorite(m, &err);
      } else if (m.resUrl.startsWith(kSavedQueues)) {
        nas::playSonosList(g_client.host(), "SQ:" + m.resUrl.substring(strlen(kSavedQueues)), m.title);
      } else {
        ok = g_client.playContainer(g_coord, m.resUrl, sonos::xmlChildText(m.rawDidl, "resMD"), &err);
      }
      g_dueTransport = g_duePosition = g_dueMedia = 0;
      break;
    }
    case CmdType::SavedQueue:
      stopFeed();
      ok = g_client.playContainer(g_coord, kSavedQueues + c.text.substring(3),
                                  sonos::savedQueueMetaData(c.text, c.list[0]), &err);
      g_dueTransport = g_duePosition = g_dueMedia = 0;
      break;
    case CmdType::AlarmEnable:
      ok = enableAlarm(c.text, c.value != 0, &err);
      pollAlarms();
      break;
    case CmdType::AlarmDelete:
      ok = g_client.destroyAlarm(c.text, &err);
      pollAlarms();
      break;
    case CmdType::AlarmCreate: {
      String id;
      ok = g_client.createAlarm(c.alarm, id, &err);
      if (!ok && err.upnpCode == 801) err.message = tr("There is already an alarm at that time");
      pollAlarms();
      break;
    }
    case CmdType::Bass:
      ok = g_client.setBass(c.value, &err);
      break;
    case CmdType::Treble:
      ok = g_client.setTreble(c.value, &err);
      break;
    case CmdType::Loudness:
      ok = g_client.setLoudness(c.value != 0, &err);
      break;
  }
  check(ok, err);
  if (!ok) {
    // Show the real state of the speaker again.
    g_holdPlay = g_holdMode = g_holdGroupVol = g_holdRoomVol = g_holdSeek = g_holdSleep = 0;
    g_dueSleep = 0;
    report(err.none() ? String(tr("Command failed")) : err.message);
  }
}

static bool popCommand(Cmd& out) {
  Lock lock;
  if (g_cmds.empty()) return false;
  out = g_cmds.front();
  g_cmds.pop_front();
  return true;
}

// ---- Wifi ----

static void beginWifi() {
  if (g_ssid.length() > 0) WiFi.begin(g_ssid.c_str(), g_password.c_str());
}

/// Wifi that was chosen on the screen.
static void loadWifi() {
  Preferences prefs;
  if (prefs.begin("wifi", false)) {
    g_ssid = prefs.getString("naam", "");
    g_password = prefs.getString("sleutel", "");
    prefs.end();
  }
  wifi_config_t kept = {};
  if (g_ssid.length() == 0 && WiFi.mode(WIFI_STA) && esp_wifi_get_config(WIFI_IF_STA, &kept) == ESP_OK) {
    // The wifi part of the board keeps the last credentials itself as well.
    char name[33] = {}, password[65] = {};
    memcpy(name, kept.sta.ssid, 32);
    memcpy(password, kept.sta.password, 64);
    g_ssid = name;
    g_password = password;
  }
  Lock lock;
  g_state.wifiName = g_ssid;
}

static void doScan() {
  bool online = WiFi.status() == WL_CONNECTED;
  if (!online) {
    // Scanning fails while the board keeps trying to connect.
    WiFi.setAutoReconnect(false);
    WiFi.disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  int found = WiFi.scanNetworks();
  std::vector<Network> list;
  for (int i = 0; i < found; i++) {
    Network n;
    n.name = WiFi.SSID(i);
    n.signal = WiFi.RSSI(i);
    n.open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    if (n.name.length() == 0) continue;
    // A network with several access points is shown once, with the strongest.
    bool known = false;
    for (size_t k = 0; k < list.size() && !known; k++) {
      if (list[k].name != n.name) continue;
      known = true;
      if (n.signal > list[k].signal) list[k] = n;
    }
    if (!known) list.push_back(n);
  }
  WiFi.scanDelete();
  std::sort(list.begin(), list.end(), [](const Network& a, const Network& b) { return a.signal > b.signal; });
  if (list.size() > 20) list.resize(20);
  if (!online) {
    WiFi.setAutoReconnect(true);
    beginWifi();
  }
  Lock lock;
  g_state.networks = list;
  g_state.wifiScanning = false;
  g_state.wifiScanned = true;
  versions.wifi++;
}

static bool waitForWifi(const String& name) {
  uint32_t start = millis();
  while (millis() - start < 15000) {
    vTaskDelay(pdMS_TO_TICKS(200));
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == name) return true;
  }
  return false;
}

static void doConnect(const String& name, const String& password) {
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(300));
  WiFi.begin(name.c_str(), password.c_str());
  bool ok = waitForWifi(name);
  if (ok) {
    g_ssid = name;
    g_password = password;
    Preferences prefs;
    if (prefs.begin("wifi", false)) {
      prefs.putString("naam", name);
      prefs.putString("sleutel", password);
      prefs.end();
    }
    notify(trf("Connected to %s", name), true);
  } else {
    WiFi.disconnect();
    vTaskDelay(pdMS_TO_TICKS(300));
    beginWifi();
    notify(trf("Could not connect to %s. Is the password right?", name), false);
  }
  Lock lock;
  g_state.wifiTrying = "";
  g_state.wifiName = g_ssid;
  if (ok) g_state.sonos = false;  // search again on another network
  versions.wifi++;
  versions.link++;
  versions.now++;
}

/// Does a wifi job from the screen. Returns false when there was none.
static bool wifiWork() {
  WifiJob job;
  String name, password;
  {
    Lock lock;
    job = g_wifiJob;
    g_wifiJob = WifiJob::None;
    name = g_newSsid;
    password = g_newPassword;
    if (job == WifiJob::Connect) g_newPassword = "";
  }
  if (job == WifiJob::Scan) doScan();
  if (job == WifiJob::Connect) doConnect(name, password);
  return job != WifiJob::None;
}

// ---- Recovering the wifi quietly ----

static const uint32_t kTryMs = 15000;       // wait at most this long for a connection
static const int kTriesToReset = 2;         // after so many failed attempts, restart the wifi part
static const uint32_t kRebootMs = 240000;   // after this long, restart the whole board
static std::atomic<int> g_lostReason{0};    // reason of the last time the wifi was lost

static void startWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  beginWifi();
}

/// Turns the wifi part of the board off and on. That helps when it is stuck.
static void resetWifi() {
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(100));
  WiFi.mode(WIFI_OFF);
  vTaskDelay(pdMS_TO_TICKS(500));
  startWifi();
}

/// Does the router still answer? A refusal counts too: then the connection is alive.
static bool routerAnswers() {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return false;
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
  sockaddr_in to = {};
  to.sin_family = AF_INET;
  to.sin_port = htons(80);
  to.sin_addr.s_addr = (uint32_t)WiFi.gatewayIP();
  bool alive = connect(s, (sockaddr*)&to, sizeof(to)) == 0 || errno == ECONNREFUSED;
  if (!alive && errno == EINPROGRESS) {
    fd_set ready;
    FD_ZERO(&ready);
    FD_SET(s, &ready);
    timeval wait = {2, 0};
    int error = 0;
    socklen_t size = sizeof(error);
    alive = select(s + 1, nullptr, &ready, nullptr, &wait) > 0 && getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &size) == 0 &&
            (error == 0 || error == ECONNREFUSED || error == ECONNRESET);
  }
  close(s);
  return alive;
}

static bool ourNetworkIsThere() {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(100));
  int found = WiFi.scanNetworks();
  bool there = found < 0;
  for (int i = 0; i < found; i++) there = there || WiFi.SSID(i) == g_ssid;
  WiFi.scanDelete();
  WiFi.setAutoReconnect(true);
  return there;
}

static void sonosTask(void*) {
  uint32_t lostAt = millis();
  bool wasOnline = false, wasReset = false;
  int tries = 0, silent = 0;
  bool wifiShown = false;
  uint32_t lastTry = millis();
  while (true) {
    if (wifiWork()) continue;
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiShown) {
        wifiShown = false;
        lostAt = lastTry = millis();
        tries = 0;
        Lock lock;
        g_state.wifi = false;
        versions.link++;
        versions.now++;
      }
      if (g_ssid.length() > 0 && millis() - lastTry > kTryMs) {
        tries++;
        if (wasOnline && millis() - lostAt > kRebootMs) {
          // Only when our network is there: a restart does not fix a router that is off.
          lostAt = millis();
          if (ourNetworkIsThere()) {
            faults::note("Board restarted: wifi does not come back, reason " + String(g_lostReason.load()));
            ESP.restart();
          }
        }
        if (tries % kTriesToReset == 0) {
          if (tries == kTriesToReset) faults::note("Wifi restarted, reason " + String(g_lostReason.load()));
          resetWifi();
        } else {
          Serial.println("WiFi: reconnecting");
          WiFi.disconnect();
          vTaskDelay(pdMS_TO_TICKS(100));
          beginWifi();
        }
        lastTry = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    lastTry = millis();
    if (!wifiShown) {
      wifiShown = true;
      if (wasOnline) faults::note("Wifi back after " + String((millis() - lostAt) / 1000) + " s, reason " + String(g_lostReason.load()));
      wasOnline = true;
      tries = 0;
      Serial.println("WiFi-IP: " + WiFi.localIP().toString());
      configTzTime("UTC0", "pool.ntp.org", "time.google.com");
      g_dueClock = 0;
      Lock lock;
      g_state.wifi = true;
      g_state.ip = WiFi.localIP().toString();
      versions.link++;
      versions.now++;
    }
    bool connected;
    {
      Lock lock;
      connected = g_state.sonos;
      if (!connected) {
        g_cmds.clear();
        g_state.groupBusy = false;
      }
    }
    if (!connected) {
      if (connectSonos()) {
        silent = 0;
        wasReset = false;
        continue;
      }
      // Connected according to the board, but does anyone really answer?
      silent = routerAnswers() ? 0 : silent + 1;
      if (silent >= 3 && !wasReset) {
        wasReset = true;  // once per outage: otherwise it disturbs the rest
        faults::note("Connected, but nothing answers");
        resetWifi();
        lastTry = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(3000));
      continue;
    }
    if (g_failures >= 4) {
      // Speaker unreachable: search again.
      g_failures = 0;
      Lock lock;
      g_state.sonos = false;
      versions.link++;
      versions.now++;
      continue;
    }
    Cmd cmd;
    if (popCommand(cmd)) {
      execute(cmd);
      continue;
    }
    static bool feedTurn = false;
    feedTurn = !feedTurn;
    if (feeding() && feedTurn) {
      feedOne();
      continue;
    }
    if (!pollOne() && !feeding()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40));
  }
}

void setPage(Page page) {
  lights::setOpen(page == Page::Lights);
  if (g_page.exchange(page) == page) return;
  g_pageChanged = true;
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void begin() {
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
    int reason = info.wifi_sta_disconnected.reason;
    if (reason != WIFI_REASON_ASSOC_LEAVE) g_lostReason = reason;
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  loadWifi();
  startWifi();
  artBegin();
  nas::begin();
  lights::begin();
  // Core 0; the screen runs on core 1.
  xTaskCreatePinnedToCore(sonosTask, "sonos", 12288, nullptr, 2, &g_task, 0);
}

}  // namespace app
