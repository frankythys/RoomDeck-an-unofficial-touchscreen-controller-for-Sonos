// SonosClient for ESP32 (Arduino).
// Ported from a Flutter app that talks to the same speakers.
// Only the Arduino environment (WiFiClient / WiFiUDP) and the standard C++ library.

#pragma once

#include <Arduino.h>
#include <vector>

namespace sonos {

const uint32_t kSoapTimeoutMs = 10000;  // 10 seconds
const uint16_t kSonosPort = 1400;

struct SoapArg {
  String name;
  String value;
};
using SoapArgs = std::vector<SoapArg>;
using SoapValues = std::vector<SoapArg>;

/// Error of a SOAP request. Empty message = no error.
struct SonosError {
  int httpStatus = 0;  // 0 = no answer (timeout or connection)
  int upnpCode = -1;   // UPnP errorCode, -1 = none
  String message;
  bool none() const { return message.length() == 0; }
};

struct SsdpResponse {
  String location;
  String server;
  String host;
};

struct SonosRoom {
  String uuid;
  String name;
  String host;
};

struct SonosGroup {
  SonosRoom coordinator;
  std::vector<SonosRoom> members;
  String name() const;
};

enum class LoopMode { Off, All, One };

struct PlayMode {
  bool shuffle = false;
  LoopMode repeat = LoopMode::Off;

  static PlayMode normal();
  static PlayMode parse(const String& value);
  String sonosValue() const;
  PlayMode toggleShuffle() const;
  PlayMode nextRepeat() const;
  bool operator==(const PlayMode& other) const;
  bool operator!=(const PlayMode& other) const;
};

struct MediaEntry {
  String id;
  String rawDidl;
  String title;
  bool isContainer = false;
  String artist;
  String album;
  bool hasAlbumArt = false;
  String albumArtUri;
  bool hasResUrl = false;
  String resUrl;
  String mimeType = "audio/mpeg";
  int childCount = -1;   // -1 = not present
  String parentId;
  int trackNumber = -1;  // -1 = not present

  bool isPlayable() const;
  String toSonosDidl() const;
};

struct Sound {
  int bass = 0;
  int treble = 0;
  bool loudness = false;
};

struct QueuePage {
  std::vector<MediaEntry> entries;
  int total = 0;
  String updateId = "0";
};

struct NowPlaying {
  bool isPlaying = false;
  String title;
  String artist;
  String album;
  bool hasArtUrl = false;
  String artUrl;
  String relTime;
  String duration;
  int trackNumber = 0;
  PlayMode playMode;
  int sleepSeconds = 0;
  bool crossfade = false;

  int positionSeconds() const;
  int durationSeconds() const;

  /// What is playing now.
  static NowPlaying parse(const String& state, const String& trackMetaData, const String& relTime,
                          const String& duration, const String& speakerBase, const String& track,
                          const String& playMode, const String& sleepTimer, bool crossfade);
};

struct SonosAlarm {
  String id;
  String startTime;
  String duration = "01:00:00";
  String recurrence = "DAILY";
  bool enabled = true;
  String roomUuid;
  String programUri;
  String programMetaData;
  String playMode = "NORMAL";
  int volume = 20;
  bool includeLinkedZones = false;

  String time() const;
  String recurrenceText() const;
  String sourceTitle() const;
  SonosAlarm withEnabled(bool on) const;
  SonosAlarm withProgram(const String& uri, const String& metaData) const;

  /// Fields for CreateAlarm/UpdateAlarm, in the order Sonos expects.
  SoapArgs toArgs() const;
};

// ---- Helpers (free to use) ----

String xmlEscape(const String& text);
String buildEnvelope(const String& serviceType, const String& action, const SoapArgs& args);
bool parseResponse(const String& action, const String& body, SoapValues& out);
bool parseFault(const String& action, int status, const String& body, SonosError& err);

std::vector<SonosGroup> parseZoneGroupState(const String& xml);
std::vector<MediaEntry> parseDidl(const String& didl);
/// Text of the first element with this name (without prefix), or empty.
String xmlChildText(const String& xml, const String& localName);
std::vector<SonosAlarm> parseAlarms(const String& xml);
String savedQueueMetaData(const String& id, const String& title);

int parseDuration(const String& text);
String formatSeekTime(int seconds);
String formatClock(int seconds);

/// Reads a value from a key/value list (empty when the key is missing).
String soapValue(const SoapValues& values, const String& name);

class SonosClient {
 public:
  explicit SonosClient(const String& host = String(), uint16_t port = kSonosPort,
                       uint32_t timeoutMs = kSoapTimeoutMs);

  void setHost(const String& host);
  String host() const { return _host; }
  void setTimeoutMs(uint32_t ms) { _timeoutMs = ms; }
  uint32_t timeoutMs() const { return _timeoutMs; }

  // ---- Discovery ----
  static std::vector<SsdpResponse> ssdpSearch(
      const String& searchTarget = "urn:schemas-upnp-org:device:ZonePlayer:1",
      uint32_t timeoutMs = 3000);
  static bool scanNetwork(std::vector<SonosGroup>& groups, String& host);
  static std::vector<String> discoverHosts(uint32_t ssdpTimeoutMs = 3000);

  /// Finds a speaker (SSDP, otherwise address by address) and asks for the groups.
  static bool discoverGroups(std::vector<SonosGroup>& groups, String* chosenHost = nullptr,
                             SonosError* err = nullptr, uint32_t ssdpTimeoutMs = 3000);

  // ---- Basics ----
  bool soapCall(const String& controlPath, const String& serviceType, const String& action,
                const SoapArgs& args, SoapValues& out, SonosError* err = nullptr);

  // ---- Topology ----
  bool getGroups(std::vector<SonosGroup>& groups, SonosError* err = nullptr);

  // ---- Playback (AVTransport) ----
  bool play(SonosError* err = nullptr);
  bool pause(SonosError* err = nullptr);
  bool stop(SonosError* err = nullptr);
  bool next(SonosError* err = nullptr);
  bool previous(SonosError* err = nullptr);

  /// Replaces the queue with tracks and plays the first one.
  bool playTracks(const SonosRoom& coordinator, const std::vector<MediaEntry>& tracks,
                  SonosError* err = nullptr);
  /// Adds tracks to the queue.
  bool enqueue(const std::vector<MediaEntry>& tracks, SonosError* err = nullptr);

  /// Reads all NowPlaying fields (5 AVTransport actions).
  bool nowPlaying(NowPlaying& out, SonosError* err = nullptr);

  bool getTransportInfo(String& state, SonosError* err = nullptr);
  bool getTransportSettings(PlayMode& playMode, SonosError* err = nullptr);
  bool getPositionInfo(String& trackMetaData, String& relTime, String& duration, int& track,
                       SonosError* err = nullptr);
  bool getMediaInfo(String& currentUri, SonosError* err = nullptr);
  /// Like getMediaInfo, with the title of the source (e.g. the radio station).
  bool getMediaTitle(String& currentUri, String& title, SonosError* err = nullptr);
  bool getCrossfadeMode(bool& on, SonosError* err = nullptr);
  bool getRemainingSleepTimerDuration(int& seconds, SonosError* err = nullptr);

  /// Sets the sleep timer; seconds < 0 turns it off (empty value).
  bool setSleepTimer(int seconds, SonosError* err = nullptr);
  bool clearSleepTimer(SonosError* err = nullptr) { return setSleepTimer(-1, err); }
  bool setCrossfade(bool on, SonosError* err = nullptr);
  bool setPlayMode(PlayMode mode, SonosError* err = nullptr);
  bool seekTime(int seconds, SonosError* err = nullptr);
  bool seekTrack(int trackNumber, SonosError* err = nullptr);
  bool setAvTransportUri(const String& currentUri, const String& metaData, SonosError* err = nullptr);
  bool addUriToQueue(const MediaEntry& track, SonosError* err = nullptr);
  /// Jumps to track number (from 1) in the queue and plays it.
  bool playQueueTrack(const SonosRoom& coordinator, int number, SonosError* err = nullptr);

  // ---- Queue (ContentDirectory + AVTransport) ----
  bool queue(QueuePage& out, SonosError* err = nullptr, int start = 0, int count = 200);
  bool savedPlaylists(std::vector<MediaEntry>& out, SonosError* err = nullptr);
  bool favorites(std::vector<MediaEntry>& out, SonosError* err = nullptr);
  bool playFavorite(const MediaEntry& favorite, SonosError* err = nullptr);
  /// Plays an album or playlist: replaces the queue with uri and starts.
  bool playContainer(const SonosRoom& coordinator, const String& uri, const String& metaData,
                     SonosError* err = nullptr);
  /// A piece of a Sonos playlist (id "SQ:n").
  bool playlistPage(const String& id, int start, int count, std::vector<MediaEntry>& out, int& total,
                    SonosError* err = nullptr);
  bool savedPlaylistUris(const String& id, std::vector<String>& out, SonosError* err = nullptr);
  bool createSavedQueue(const String& title, const std::vector<MediaEntry>& tracks, String& id,
                        SonosError* err = nullptr);
  bool destroySavedQueue(const String& id, SonosError* err = nullptr);
  bool fullQueue(std::vector<MediaEntry>& out, SonosError* err = nullptr);
  bool removeFromQueue(int number, const String& updateId, SonosError* err = nullptr);
  /// Moves track from (from 1) to the place before track insertBefore.
  bool reorderQueue(int from, int insertBefore, const String& updateId, SonosError* err = nullptr);
  bool clearQueue(SonosError* err = nullptr);

  // ---- Volume and sound (RenderingControl / GroupRenderingControl) ----
  bool groupVolume(int& volume, SonosError* err = nullptr);
  bool setGroupVolume(int volume, SonosError* err = nullptr);
  bool snapshotGroupVolume(SonosError* err = nullptr);
  bool groupMuted(bool& muted, SonosError* err = nullptr);
  bool setGroupMuted(bool mute, SonosError* err = nullptr);

  bool volume(int& volume, SonosError* err = nullptr);
  bool setVolume(int volume, SonosError* err = nullptr);
  bool channelVolume(const String& channel, int& volume, SonosError* err = nullptr);
  bool setChannelVolume(const String& channel, int volume, SonosError* err = nullptr);

  bool sound(Sound& out, SonosError* err = nullptr);
  bool setBass(int bass, SonosError* err = nullptr);
  bool setTreble(int treble, SonosError* err = nullptr);
  bool setLoudness(bool on, SonosError* err = nullptr);
  bool muted(bool& muted, SonosError* err = nullptr);
  bool setMuted(bool mute, SonosError* err = nullptr);

  // ---- Group (AVTransport) ----
  /// Joins this room to the group of coordinator.
  bool join(const SonosRoom& coordinator, SonosError* err = nullptr);
  /// Takes this room out of its group.
  bool leave(SonosError* err = nullptr);
  /// Hands the group of this coordinator over to newCoordinator.
  bool delegate(const SonosRoom& newCoordinator, SonosError* err = nullptr);

  /// Pauses music; TV sound (x-sonos-htastream) is left alone.
  bool pauseMusic(bool& paused, SonosError* err = nullptr);

  // ---- Alarms (AlarmClock) ----
  /// Difference between the local time of Sonos and UTC, in seconds.
  bool timeOffset(int& seconds, SonosError* err = nullptr);
  bool listAlarms(std::vector<SonosAlarm>& out, SonosError* err = nullptr);
  bool createAlarm(const SonosAlarm& alarm, String& id, SonosError* err = nullptr);
  bool updateAlarm(const SonosAlarm& alarm, SonosError* err = nullptr);
  bool destroyAlarm(const String& id, SonosError* err = nullptr);

 private:
  String _host;
  uint16_t _port;
  uint32_t _timeoutMs;

  bool _av(const String& action, const SoapArgs& args, SoapValues& out, SonosError* err);
  bool _rc(const String& action, const SoapArgs& args, SoapValues& out, SonosError* err);
  bool _avSimple(const String& action, const SoapArgs& args, SonosError* err);
  bool _rcSimple(const String& action, const SoapArgs& args, SonosError* err);
  bool _addToQueue(const MediaEntry& track, SonosError* err);
  bool _browseSpeaker(const String& objectId, int start, int requested, std::vector<MediaEntry>& entries,
                      int& total, SonosError* err);
  bool _browseAll(const String& objectId, std::vector<MediaEntry>& out, SonosError* err);
};

}  // namespace sonos
