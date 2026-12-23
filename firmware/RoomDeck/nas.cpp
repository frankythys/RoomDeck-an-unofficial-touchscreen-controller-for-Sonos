#include "nas.h"

#include <Preferences.h>

#include <algorithm>
#include <mutex>
#include <new>

#include "fetch.h"
#include "lang.h"
#include "sonos_app.h"

namespace nas {

std::atomic<uint32_t> version{0};

static const int kPage = 200;         // tracks per request in "All tracks"
static const size_t kMaxQueue = 200;  // at most this many tracks go to Sonos at once
static const size_t kMaxPlaylist = 500;

static std::mutex g_mutex;
static TaskHandle_t g_task = nullptr;
static Answer g_answer;
static String g_address;  // empty = no music server

// Pending requests. A newer browse request replaces the previous one.
static String g_openWhere;
static int g_openOffset = 0;
static int g_jumpLetter = -1;
struct Use {
  String where;
  Action action = Action::Play;
  String host;   // only for a Sonos playlist
  String title;
};
static std::vector<Use> g_uses;

List::~List() {
  heap_caps_free(items);
  heap_caps_free(text);
}

// ---------------------------------------------------------------------------
// Reading JSON. Texts are converted in place and get a trailing zero; nothing
// is copied.
// ---------------------------------------------------------------------------

class Json {
 public:
  Json(char* begin, char* end) : p(begin), _end(end) {}

  bool take(char c) {
    space();
    if (p >= _end || *p != c) return false;
    p++;
    return true;
  }

  /// Next name in an object; false at the end.
  bool key(const char*& name, bool& first) {
    if (take('}')) return false;
    if (!first && !take(',')) return false;
    first = false;
    char* s = string();
    if (s == nullptr || !take(':')) return false;
    name = s;
    return true;
  }

  char* string() {
    space();
    if (p >= _end || *p != '"') return nullptr;
    char* start = ++p;
    char* out = start;
    while (p < _end && *p != '"') {
      if (*p != '\\') {
        *out++ = *p++;
        continue;
      }
      if (++p >= _end) return nullptr;
      char c = *p++;
      switch (c) {
        case 'n': case 'r': case 't': *out++ = ' '; break;
        case 'b': case 'f': break;
        case 'u': out = utf8(out, unicode()); break;
        default: *out++ = c;
      }
    }
    if (p >= _end) return nullptr;
    p++;
    *out = 0;
    return start;
  }

  int number() {
    space();
    int v = atoi(p);
    skip();
    return v;
  }

  bool boolean() {
    space();
    bool v = p < _end && *p == 't';
    skip();
    return v;
  }

  void skip() {
    space();
    if (p >= _end) return;
    if (*p == '"') {
      p++;
      while (p < _end && *p != '"') p += *p == '\\' ? 2 : 1;
      p++;
      return;
    }
    if (*p == '{' || *p == '[') {
      int depth = 0;
      while (p < _end) {
        if (*p == '"') {
          skip();
          continue;
        }
        if (*p == '{' || *p == '[') depth++;
        if (*p == '}' || *p == ']') depth--;
        p++;
        if (depth == 0) return;
      }
      return;
    }
    while (p < _end && *p != ',' && *p != '}' && *p != ']') p++;
  }

  void space() {
    while (p < _end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
  }

  char* p;

 private:
  char* _end;

  uint32_t unicode() {
    uint32_t v = hex4();
    if (v >= 0xD800 && v < 0xDC00 && p + 6 <= _end && p[0] == '\\' && p[1] == 'u') {
      p += 2;
      v = 0x10000 + ((v - 0xD800) << 10) + (hex4() - 0xDC00);
    }
    return v;
  }

  uint32_t hex4() {
    uint32_t v = 0;
    for (int i = 0; i < 4 && p < _end; i++) {
      char c = *p++;
      v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return v;
  }

  static char* utf8(char* out, uint32_t v) {
    if (v < 0x20) return out;
    if (v < 0x80) {
      *out++ = (char)v;
    } else if (v < 0x800) {
      *out++ = (char)(0xC0 | (v >> 6));
      *out++ = (char)(0x80 | (v & 63));
    } else if (v < 0x10000) {
      *out++ = (char)(0xE0 | (v >> 12));
      *out++ = (char)(0x80 | ((v >> 6) & 63));
      *out++ = (char)(0x80 | (v & 63));
    } else {
      *out++ = (char)(0xF0 | ((v >> 18) & 7));
      *out++ = (char)(0x80 | ((v >> 12) & 63));
      *out++ = (char)(0x80 | ((v >> 6) & 63));
      *out++ = (char)(0x80 | (v & 63));
    }
    return out;
  }
};

/// Adds a row; the table grows in PSRAM.
static bool append(List& list, int& capacity, const Item& item) {
  if (list.count == capacity) {
    int want = capacity == 0 ? 16 : capacity * 2;
    Item* bigger = (Item*)heap_caps_realloc(list.items, want * sizeof(Item), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (bigger == nullptr) return false;
    list.items = bigger;
    capacity = want;
  }
  list.items[list.count++] = item;
  return true;
}

/// Reads a list of objects. Only the fields we show matter.
static bool parseItems(Json& in, Kind kind, List& list, int& capacity) {
  if (!in.take('[')) return false;
  if (in.take(']')) return true;
  do {
    Item item;
    item.kind = kind;
    in.space();
    if (*in.p == 'n') {  // null: not found; the position still counts
      in.skip();
      if (!append(list, capacity, item)) return false;
      continue;
    }
    if (!in.take('{')) return false;
    bool first = true;
    const char* name;
    while (in.key(name, first)) {
      String k = name;
      if (k == "id" || k == "albumId") {
        char* s = in.string();
        if (s == nullptr) in.skip();
        else if (k == "id") item.id = s;
        else item.albumId = s;
      } else if (k == "title" || k == "artist" || k == "album") {
        char* s = in.string();
        if (s == nullptr) in.skip();  // null
        else if (k == "title") item.title = s;
        else if (k == "artist") item.artist = s;
        else item.album = s;
      } else if (k == "hasArt") {
        item.art = in.boolean();
      } else if (k == (kind == Kind::Artist ? "albumCount" : "trackCount")) {
        item.count = in.number();
      } else {
        in.skip();
      }
    }
    if (kind == Kind::Artist) item.id = item.title = item.artist;
    if (kind == Kind::Album) item.title = item.album;
    if (!append(list, capacity, item)) return false;
  } while (in.take(','));
  return in.take(']');
}

/// Converts an answer of the server. Returns false for unreadable data.
static bool parseAnswer(List& list, size_t length) {
  Json in((char*)list.text, (char*)list.text + length);
  int capacity = 0;
  if (!in.take('{')) return false;
  bool first = true;
  const char* name;
  list.total = -1;
  // A search returns three lists; artists and albums belong on top.
  int tracks = 0;
  while (in.key(name, first)) {
    String k = name;
    bool ok = true;
    if (k == "artists") ok = parseItems(in, Kind::Artist, list, capacity);
    else if (k == "albums") ok = parseItems(in, Kind::Album, list, capacity);
    else if (k == "items" || k == "tracks") {
      ok = parseItems(in, Kind::Track, list, capacity);
      tracks = list.count;
    } else if (k == "total") list.total = in.number();
    else if (k == "hasArt") {
      if (!in.boolean()) list.album = "-";  // album without a cover
    }
    else in.skip();
    if (!ok) return false;
  }
  if (tracks > 0 && tracks < list.count) {
    std::stable_sort(list.items, list.items + list.count,
                     [](const Item& a, const Item& b) { return a.kind < b.kind; });
  }
  if (list.total < 0) list.total = list.count;
  return true;
}

// ---------------------------------------------------------------------------
// Music server
// ---------------------------------------------------------------------------

static String encode(const String& text) {
  static const char* hex = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < text.length(); i++) {
    uint8_t c = (uint8_t)text[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

String address() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_address;
}

void setAddress(const String& value) {
  String clean = value;
  clean.trim();
  if (clean.startsWith("http://")) clean = clean.substring(7);
  while (clean.endsWith("/")) clean.remove(clean.length() - 1);
  if (clean.length() > 0 && clean.indexOf(':') < 0) clean += ":8970";
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_address = clean;
  }
  Preferences prefs;
  if (!prefs.begin("nas", false)) return;
  prefs.putString("adres", clean);
  prefs.end();
}

String artUrl(const char* albumId) { return "http://" + address() + "/art/" + albumId; }
String streamUrl(const char* trackId) { return "http://" + address() + "/stream/" + trackId; }

static ListPtr startMenu() {
  static const struct {
    const char* id;
    const char* title;
  } kRows[] = {{"ART", "Artists"}, {"ALB", "Albums"}, {"ALL", "All tracks"}};
  std::shared_ptr<List> list = std::make_shared<List>();
  int capacity = 0;
  for (const auto& row : kRows) {
    Item item;
    item.kind = Kind::Category;
    item.id = row.id;
    item.title = tr(row.title);
    append(*list, capacity, item);
  }
  list->total = list->count;
  return list;
}

/// Asks the server something and converts the answer. json = body of a POST.
static std::shared_ptr<List> request(const String& path, const String& json, String& error) {
  MemorySink sink;
  int code = fetchUrl("http://" + address() + path, sink, 10000, json);
  if (code <= 0) {
    error = tr("The music server does not answer");
    return nullptr;
  }
  if (code != HTTP_CODE_OK) {
    error = trf("The music server returned error %s", String(code));
    return nullptr;
  }
  std::shared_ptr<List> list = std::make_shared<List>();
  size_t length = sink.length;
  if (sink.write((uint8_t)0) != 1 || sink.overflow) {
    error = tr("The answer of the music server is too large");
    return nullptr;
  }
  list->text = sink.release();
  // The receive buffer is generous; give the rest back.
  uint8_t* exact = (uint8_t*)heap_caps_realloc(list->text, length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (exact != nullptr) list->text = exact;
  if (!parseAnswer(*list, length)) {
    error = tr("The answer of the music server is unreadable");
    return nullptr;
  }
  return list;
}

static ListPtr load(const String& where, int offset, int limit, String& error) {
  if (where == "0") return startMenu();
  String path;
  if (where == "ART") path = "/api/artists";
  else if (where == "ALB") path = "/api/albums";
  else if (where == "ALL") path = "/api/tracks?offset=" + String(offset) + "&limit=" + String(limit);
  else if (where.startsWith("artist:")) path = "/api/artist/" + encode(where.substring(7)) + "/albums";
  else if (where.startsWith("album:")) path = "/api/album/" + encode(where.substring(6));
  else if (where.startsWith("search:")) path = "/api/search?limit=200&q=" + encode(where.substring(7));
  std::shared_ptr<List> list = request(path, "", error);
  if (!list) return nullptr;
  if (where.startsWith("album:") && list->album != "-") list->album = where.substring(6);
  if (list->album == "-") list->album = "";
  list->offset = where == "ALL" ? offset : 0;
  return list;
}

int letterOf(const char* title) {
  const uint8_t* s = (const uint8_t*)title;
  while (*s == ' ') s++;
  uint32_t c = *s;
  if (c >= 0xC0 && c < 0xE0 && s[1] != 0) c = ((c & 31) << 6) | (s[1] & 63);
  else if (c >= 0x80) return c >= 0xE3 ? 27 : 0;  // punctuation such as quotation marks
  if (c < 0x80) return isalpha(c) ? (c | 32) - 'a' + 1 : 0;
  // Accented letters are filed under the plain letter.
  static const char* kLatin = "aaaaaaaceeeeiiiidnooooo.ouuuuyts";  // 0xC0-0xDF and 0xE0-0xFF
  if (c >= 0xC0 && c <= 0xFF) {
    char base = kLatin[(c - 0xC0) & 31];
    if (c == 0xFF) base = 'y';
    return base == '.' ? 0 : base - 'a' + 1;
  }
  return c < 0xC0 ? 0 : 27;
}

static void publish(const Answer& answer) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_answer = answer;
  version++;
}

/// Halves the search area each time; every step requests one track.
static void findLetter(int letter) {
  Answer a;
  a.where = "ALL";
  ListPtr one = load("ALL", 0, 1, a.error);
  int low = 0, high = one ? one->total : 0;
  while (one && low < high) {
    int middle = (low + high) / 2;
    one = load("ALL", middle, 1, a.error);
    if (!one || one->count == 0) break;
    if (letterOf(one->items[0].title) >= letter) high = middle;
    else low = middle + 1;
  }
  if (one) {
    if (low >= one->total) low = one->total - 1;
    a.list = load("ALL", low > 20 ? low - 20 : 0, kPage, a.error);
    a.jump = low;
  }
  publish(a);
}

template <typename T>
static void mix(std::vector<T>& v) {
  for (size_t i = v.size(); i > 1; i--) std::swap(v[i - 1], v[random((long)i)]);
}

/// Collects the tracks of an album, or of all albums of an artist. With shuffle
/// the albums are taken in random order.
static void collect(const String& where, size_t limit, bool shuffle, std::vector<Ref>& out, String& error) {
  ListPtr list = load(where, 0, kPage, error);
  if (!list) return;
  std::vector<int> order;
  for (int i = 0; i < list->count; i++) order.push_back(i);
  if (shuffle) mix(order);
  for (size_t k = 0; k < order.size() && out.size() < limit; k++) {
    int i = order[k];
    if (list->items[i].kind == Kind::Track) {
      Ref r;
      r.list = list;
      r.index = i;
      out.push_back(r);
    } else if (list->items[i].kind == Kind::Album) {
      collect(String("album:") + list->items[i].id, limit, shuffle, out, error);
      if (error.length() > 0) return;
    }
  }
}

static void execute(const Use& u) {
  std::vector<Ref> tracks;
  String error;
  bool shuffle = u.action == Action::Shuffle;
  collect(u.where, shuffle ? 2 * kMaxQueue : kMaxQueue, shuffle, tracks, error);
  if (tracks.empty()) {
    app::notify(error.length() > 0 ? error : String(tr("No tracks found")), false);
    return;
  }
  if (shuffle) {
    mix(tracks);
  }
  if (tracks.size() > kMaxQueue) tracks.resize(kMaxQueue);
  app::playTracks(tracks, u.action != Action::Queue);
}

// ---- Sonos playlists ----

/// File name from an address like x-file-cifs://nas/Music/Folder/02%20Title.mp3.
static String fileName(const String& uri) {
  int cut = uri.indexOf('?');
  String path = cut >= 0 ? uri.substring(0, cut) : uri;
  path = path.substring(path.lastIndexOf('/') + 1);
  String out;
  for (size_t i = 0; i < path.length(); i++) {
    if (path[i] == '%' && i + 2 < path.length() && isxdigit((uint8_t)path[i + 1]) && isxdigit((uint8_t)path[i + 2])) {
      out += (char)strtol(path.substring(i + 1, i + 3).c_str(), nullptr, 16);
      i += 2;
    } else {
      out += path[i];
    }
  }
  return out;
}

static String quoted(const String& text) {
  String out = "\"";
  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];
    if ((uint8_t)c < 0x20) continue;
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

/// A track that already comes from our own server: only the address may differ.
static ListPtr ownTrack(const sonos::MediaEntry& e) {
  String id = e.resUrl.substring(e.resUrl.indexOf("/stream/") + 8);
  const String* parts[4] = {&id, &e.title, &e.artist, &e.album};
  size_t size = 0;
  for (const String* s : parts) size += s->length() + 1;
  std::shared_ptr<List> list = std::make_shared<List>();
  list->text = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (list->text == nullptr) return nullptr;
  char* at = (char*)list->text;
  Item item;
  const char** fields[4] = {&item.id, &item.title, &item.artist, &item.album};
  for (int i = 0; i < 4; i++) {
    memcpy(at, parts[i]->c_str(), parts[i]->length() + 1);
    *fields[i] = at;
    at += parts[i]->length() + 1;
  }
  int capacity = 0;
  if (!append(*list, capacity, item)) return nullptr;
  list->total = 1;
  return list;
}

/// Looks up all tracks of a playlist. Returns false when Sonos had better play
/// the list itself.
static bool resolveList(const Use& u, std::vector<Ref>& out, int& missing, String& reason) {
  sonos::SonosClient speaker(u.host);
  speaker.setTimeoutMs(5000);
  int start = 0, total = 1;
  while (start < total && out.size() < kMaxPlaylist) {
    // In pieces: a long list does not fit in memory at once.
    String json;
    std::vector<ListPtr> own;  // empty = track to look up
    {
      std::vector<sonos::MediaEntry> page;
      sonos::SonosError err;
      if (!speaker.playlistPage(u.where, start, 20, page, total, &err)) {
        reason = err.none() ? String(tr("Could not read the playlist")) : err.message;
        return start > 0;
      }
      if (page.empty()) break;
      for (size_t i = 0; i < page.size(); i++) {
        const String& uri = page[i].resUrl;
        if (uri.startsWith("http") && uri.indexOf("/stream/") > 0) {
          own.push_back(ownTrack(page[i]));
        } else if (uri.startsWith("x-file-cifs:")) {
          own.push_back(nullptr);
          json += (json.length() > 0 ? "," : "") + quoted(fileName(uri));
        } else {
          Serial.println("Playlist: other kind of track: " + uri);
          return false;  // only Sonos itself can play Spotify and other services
        }
      }
      // The memory of this page is released here, before we ask the server anything:
      // wifi needs the same small internal memory.
    }
    ListPtr found;
    if (json.length() > 0) {
      found = request("/api/resolve", "{\"files\":[" + json + "]}", reason);
      if (!found) return false;
    }
    int next = 0;
    for (size_t i = 0; i < own.size(); i++) {
      Ref r;
      r.list = own[i];
      if (!r.list) {
        r.list = found;
        r.index = next++;
      }
      const Item* item = r.list ? r.list->at(r.index) : nullptr;
      if (item == nullptr || item->id[0] == 0) missing++;
      else out.push_back(r);
    }
    start += (int)own.size();
  }
  return true;
}

static void executeList(const Use& u) {
  app::notify(trf("Loading playlist: %s", u.title), true);
  std::vector<Ref> tracks;
  int missing = 0;
  String reason;
  // Without a music server Sonos simply plays the list itself.
  if (address().length() == 0 || !resolveList(u, tracks, missing, reason)) {
    if (reason.length() > 0) app::notify(reason, false);
    app::playSavedQueue(u.where, u.title);
    return;
  }
  if (tracks.empty()) {
    app::notify(trf("No track of %s is on your NAS any more", u.title), false);
    return;
  }
  app::playTracks(tracks, true);
  if (missing > 0) {
    app::notify(trn(missing, "1 track is no longer on your NAS", "%s tracks are no longer on your NAS"), false);
  }
}

static void nasTask(void*) {
  while (true) {
    String where;
    int offset = 0, letter = -1;
    Use use;
    bool haveUse = false;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (!g_uses.empty()) {
        use = g_uses.front();
        g_uses.erase(g_uses.begin());
        haveUse = true;
      } else if (g_openWhere.length() > 0) {
        where = g_openWhere;
        offset = g_openOffset;
        g_openWhere = "";
      } else {
        letter = g_jumpLetter;
        g_jumpLetter = -1;
      }
    }
    if (haveUse) {
      if (use.host.length() > 0) executeList(use);
      else execute(use);
    } else if (where.length() > 0) {
      Answer a;
      a.where = where;
      a.list = load(where, offset, kPage, a.error);
      publish(a);
    } else if (letter >= 0) {
      findLetter(letter);
    } else {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
  }
}

// ---------------------------------------------------------------------------
// Requests from the screen
// ---------------------------------------------------------------------------

static void wake() {
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void open(const String& where, int offset) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_openWhere = where;
    g_openOffset = offset < 0 ? 0 : offset;
    g_jumpLetter = -1;
  }
  wake();
}

void jump(int letter) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_openWhere = "";
    g_jumpLetter = letter;
  }
  wake();
}

Answer answer() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_answer;
}

void use(const String& where, Action action) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_uses.size() >= 5) return;
    Use u;
    u.where = where;
    u.action = action;
    g_uses.push_back(u);
  }
  wake();
}

void playSonosList(const String& host, const String& id, const String& title) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_uses.size() >= 5) return;
    Use u;
    u.where = id;
    u.host = host;
    u.title = title;
    g_uses.push_back(u);
  }
  wake();
}

void playFrom(ListPtr list, int index) {
  std::vector<Ref> tracks;
  if (!list) return;
  for (int k = 0; k < list->count && tracks.size() < kMaxQueue; k++) {
    Ref r;
    r.list = list;
    r.index = list->offset + (index - list->offset + k) % list->count;
    if (r.item().kind == Kind::Track) tracks.push_back(r);
  }
  app::playTracks(tracks, true);
}

void queueOne(ListPtr list, int index) {
  if (!list || list->at(index) == nullptr) return;
  Ref r;
  r.list = list;
  r.index = index;
  app::playTracks({r}, false);
}

void loadSettings() {
  Preferences prefs;
  if (!prefs.begin("nas", false)) return;
  g_address = prefs.getString("adres", "");
  prefs.end();
}

void begin() {
  xTaskCreatePinnedToCore(nasTask, "nas", 10240, nullptr, 1, &g_task, 0);
}

}  // namespace nas
