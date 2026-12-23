// Music from a NAS, through the music server in this repository (port 8970).
// Everything runs in a separate task: the screen and Sonos never wait for it.
#pragma once

#include <Arduino.h>
#include <atomic>
#include <memory>
#include <vector>

namespace nas {

enum class Kind : uint8_t { Category, Artist, Album, Track };

/// Points to text in List::text; valid as long as the list exists.
struct Item {
  Kind kind = Kind::Track;
  bool art = false;
  int count = 0;  // number of albums (artist) or tracks (album)
  const char* id = "";
  const char* title = "";
  const char* artist = "";
  const char* album = "";
  const char* albumId = "";  // only known for tracks from a playlist
};

/// A downloaded list. Lives completely in PSRAM: the whole answer of the server in
/// one block, with the texts inside it.
struct List {
  Item* items = nullptr;
  int count = 0;
  int offset = 0;  // position of items[0] in the complete list
  int total = 0;
  uint8_t* text = nullptr;
  String album;  // album this list belongs to (for the cover), or empty

  List() = default;
  List(const List&) = delete;
  List& operator=(const List&) = delete;
  ~List();
  const Item* at(int index) const {
    return index >= offset && index < offset + count ? &items[index - offset] : nullptr;
  }
};
typedef std::shared_ptr<const List> ListPtr;

/// A track in a list.
struct Ref {
  ListPtr list;
  int index = 0;
  const Item& item() const { return *list->at(index); }
};

/// Answer to open() or jump().
struct Answer {
  String where;
  ListPtr list;
  String error;
  int jump = -1;  // after jump(): position of the letter
};

/// Goes up with every new answer.
extern std::atomic<uint32_t> version;

/// Reads the stored address; needed before the screen is built.
void loadSettings();
void begin();
/// where: "0" (start), "ART", "ALB", "ALL", "artist:name", "album:id" or "search:text".
/// Only "ALL" comes in pieces: around offset.
void open(const String& where, int offset = 0);
/// Finds the first track in "ALL" from this letter on (0 = digits and symbols, 1 = A).
void jump(int letter);
Answer answer();

enum class Action : uint8_t { Play, Shuffle, Queue };
/// Play all tracks of an album or artist, or add them to the queue.
void use(const String& where, Action action);
/// Plays the tracks of a list from index on; what came before goes to the end.
void playFrom(ListPtr list, int index);
void queueOne(ListPtr list, int index);
/// Plays a Sonos playlist. Such lists often contain old paths on the NAS, so the
/// music server looks up every track. When the list contains something else
/// (Spotify, ...) or the server is gone, Sonos plays the list
/// itself.
void playSonosList(const String& host, const String& id, const String& title);

/// 0 = digits and symbols, 1 = A ... 26 = Z, 27 = other scripts.
int letterOf(const char* title);

String artUrl(const char* albumId);
String streamUrl(const char* trackId);
String address();
void setAddress(const String& address);

}  // namespace nas
