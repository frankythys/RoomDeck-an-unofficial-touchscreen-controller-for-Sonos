// Shared state and background task for all Sonos traffic.
// The screen never talks to the speakers itself: it reads the state and puts
// commands in a queue. That way the network never blocks the screen.
#pragma once

#include <Arduino.h>
#include <atomic>
#include <mutex>
#include <vector>

#include "nas.h"
#include "sonos_client.h"

namespace app {

enum class Page : uint8_t { Now, Rooms, Music, Queue, Volume, Groups, Lights, Settings, Sleep, Alarms, Wifi };

struct Room {
  String uuid;
  String name;
  String host;
  int volume = -1;           // -1 = not read yet
  bool muted = false;
  bool active = false;       // belongs to the active group
  bool coordinator = false;  // coordinator of the active group
  String groupUuid;          // coordinator of the group this room is in
};

/// Rooms that play together (a single room is a group of one).
struct Group {
  String uuid;  // coordinator
  String name;  // Living Room + Kitchen
  int count = 1;
  bool active = false;   // being controlled now
  bool playing = false;  // only kept for groups that are not active
  String title;
};

struct QueueItem {
  int number = 0;  // position in the queue, from 1
  String title;
  String artist;
  String art;
};

struct MusicItem {
  const char* type = "";  // Favorite, Radio or Playlist; translated on screen
  String title;
  String sub;
  String art;
  bool playlist = false;  // Sonos playlist: can be used as alarm music
  String id;              // only for a playlist: SQ:n
  String uri;
};

struct Alarm {
  String id;  // empty until Sonos has confirmed the new alarm
  String time;        // 07:30
  String recurrence;  // DAILY, WEEKDAYS, WEEKENDS, ONCE or ON_ with day digits (0 = Sunday)
  bool enabled = true;
  String roomUuid;
  String source;
  int volume = 0;
};

struct Network {
  String name;
  int signal = 0;  // dBm
  bool open = false;
};

struct State {
  // Connection
  bool wifi = false;
  bool clockReady = false;  // time zone of Sonos known
  String wifiName;            // network we use; empty = nothing set yet
  String wifiTrying;          // network being tried now
  bool wifiScanning = false;
  bool wifiScanned = false;
  std::vector<Network> networks;  // strongest first
  bool sonos = false;
  String ip;
  // Now playing
  bool playing = false;
  String title;
  String artist;
  String album;
  int position = 0;         // seconds at moment positionAt
  uint32_t positionAt = 0;  // millis()
  int duration = 0;         // 0 = live
  int track = 0;
  bool fromQueue = false;
  bool tv = false;          // coordinator plays TV sound
  sonos::PlayMode playMode;
  // Group and rooms
  String groupName;
  std::vector<Room> rooms;
  std::vector<Group> groups;
  bool groupBusy = false;  // a group change is in progress
  int activeCount = 0;
  int groupVolume = 0;
  bool groupMuted = false;
  // Sleep timer
  int sleepLeft = 0;        // seconds at moment sleepAt, 0 = off
  uint32_t sleepAt = 0;     // millis()
  // Queue: the upcoming tracks
  std::vector<QueueItem> queue;
  int queueTotal = 0;
  bool queueLoaded = false;
  // Music
  std::vector<MusicItem> music;
  bool musicLoaded = false;
  // Alarms of the whole house, sorted by time
  std::vector<Alarm> alarms;
  bool alarmsLoaded = false;
  // Sound of the coordinator
  sonos::Sound sound;
  // Latest message
  String notice;
  bool noticeGood = false;
};

/// Goes up as soon as that part of the state changes.
struct Versions {
  std::atomic<uint32_t> link{1}, now{1}, rooms{1}, volume{1}, queue{1}, music{1}, sound{1}, alarms{1}, wifi{1}, notice{0};
};
extern Versions versions;

/// Hold this while you read state(). Only for a short time.
class Lock {
 public:
  Lock();
  ~Lock();
};
const State& state();

/// Starts wifi and the background task.
void begin();

/// Reports which screen is open; decides what gets refreshed.
void setPage(Page page);

// ---- Commands (return immediately) ----
void playPause();
void next();
void previous();
void seek(int seconds);
void toggleShuffle();
void nextRepeat();
void setGroupVolume(int volume);
void toggleGroupMute();
void setRoomVolume(const String& uuid, int volume);
void toggleRoomMute(const String& uuid);
/// Stops the music of the active group after this many minutes; 0 = timer off.
void setSleepTimer(int minutes);
/// Pauses the music in all rooms. TV sound keeps playing.
void stopAll();
/// From now on control this group (uuid of the coordinator).
void selectGroup(const String& uuid);
/// Makes exactly these rooms the active group.
void setGroup(const std::vector<String>& uuids);
void queuePlay(int number);
void queueMove(int number, bool up);
void queueRemove(int number);
void queueClear();
void playMusic(int index);
/// Plays tracks from the NAS (replace) or adds them to the end of the queue.
void playTracks(const std::vector<nas::Ref>& tracks, bool replace);
/// Lets Sonos itself play a playlist (id "SQ:n").
void playSavedQueue(const String& id, const String& title);
/// Shows a message on the screen.
void notify(const String& text, bool good);
void scanWifi();
/// Tries this network. When it works it is stored; otherwise the board returns
/// to the previous one.
void connectWifi(const String& name, const String& password);
void setAlarmEnabled(const String& id, bool on);
void deleteAlarm(const String& id);
/// Sets a new alarm. An empty programUri gives the Sonos chime.
void createAlarm(const sonos::SonosAlarm& alarm);
void setBass(int value);
void setTreble(int value);
void setLoudness(bool on);

}  // namespace app
