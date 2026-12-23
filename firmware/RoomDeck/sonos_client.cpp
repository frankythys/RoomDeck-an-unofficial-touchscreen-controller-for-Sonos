// SonosClient for ESP32 (Arduino) - implementation.
// Exact paths, service types, envelope and argument order.

#include "sonos_client.h"

#include "lang.h"

#include <WiFi.h>
#include <WiFiUdp.h>

#include <algorithm>

namespace sonos {

static const char* kAvPath = "/MediaRenderer/AVTransport/Control";
static const char* kRcPath = "/MediaRenderer/RenderingControl/Control";
static const char* kGroupRcPath = "/MediaRenderer/GroupRenderingControl/Control";
static const char* kContentDirPath = "/MediaServer/ContentDirectory/Control";
static const char* kAlarmPath = "/AlarmClock/Control";
static const char* kTopologyPath = "/ZoneGroupTopology/Control";

static const char* kAvService = "urn:schemas-upnp-org:service:AVTransport:1";
static const char* kRcService = "urn:schemas-upnp-org:service:RenderingControl:1";
static const char* kGroupRcService = "urn:schemas-upnp-org:service:GroupRenderingControl:1";
static const char* kContentDirService = "urn:schemas-upnp-org:service:ContentDirectory:1";
static const char* kAlarmService = "urn:schemas-upnp-org:service:AlarmClock:1";
static const char* kTopologyService = "urn:schemas-upnp-org:service:ZoneGroupTopology:1";

static const int kMaxQueueLength = 1000;

// ---------------------------------------------------------------------------
// Small text and XML helpers
// ---------------------------------------------------------------------------

static bool startsWith(const String& s, const char* prefix) {
  return s.startsWith(prefix);
}

static String trimmedCopy(const String& s) {
  int a = 0;
  int b = (int)s.length() - 1;
  while (a <= b && isspace((unsigned char)s[a])) a++;
  while (b >= a && isspace((unsigned char)s[b])) b--;
  if (b < a) return String();
  return s.substring(a, b + 1);
}

static bool isSpaceChar(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool isNameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' ||
         c == '_' || c == '-' || c == '.';
}

static bool parseIntStrict(const String& raw, int& value) {
  String s = trimmedCopy(raw);
  if (s.length() == 0) return false;
  int i = 0;
  bool neg = false;
  if (s[i] == '-' || s[i] == '+') {
    neg = (s[i] == '-');
    i++;
  }
  if (i >= (int)s.length()) return false;
  long v = 0;
  for (; i < (int)s.length(); i++) {
    char c = s[i];
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
    if (v > 2147483647L) return false;
  }
  value = (int)(neg ? -v : v);
  return true;
}

static void appendUtf8(String& out, unsigned long cp) {
  if (cp <= 0x7F) {
    out += (char)cp;
  } else if (cp <= 0x7FF) {
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  } else if (cp <= 0xFFFF) {
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  } else {
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

/// Converts XML entities (&lt; &gt; &amp; &quot; &apos; and numeric) - once.
static String decodeXml(const String& s) {
  String out;
  out.reserve(s.length());
  int len = (int)s.length();
  for (int i = 0; i < len; i++) {
    char c = s[i];
    if (c != '&') {
      out += c;
      continue;
    }
    int semi = s.indexOf(';', i + 1);
    if (semi < 0 || semi - i > 10) {
      out += c;
      continue;
    }
    String tok = s.substring(i + 1, semi);
    bool ok = true;
    if (tok == "lt") {
      out += '<';
    } else if (tok == "gt") {
      out += '>';
    } else if (tok == "amp") {
      out += '&';
    } else if (tok == "quot") {
      out += '"';
    } else if (tok == "apos") {
      out += '\'';
    } else if (tok.length() >= 2 && tok[0] == '#') {
      unsigned long cp = 0;
      bool hex = (tok[1] == 'x' || tok[1] == 'X');
      int start = hex ? 2 : 1;
      if (start >= (int)tok.length()) {
        ok = false;
      } else {
        for (int k = start; k < (int)tok.length(); k++) {
          char h = tok[k];
          int d;
          if (h >= '0' && h <= '9') {
            d = h - '0';
          } else if (hex && h >= 'a' && h <= 'f') {
            d = h - 'a' + 10;
          } else if (hex && h >= 'A' && h <= 'F') {
            d = h - 'A' + 10;
          } else {
            ok = false;
            break;
          }
          cp = cp * (hex ? 16 : 10) + d;
          if (cp > 0x10FFFFUL) {
            ok = false;
            break;
          }
        }
        if (ok) appendUtf8(out, cp);
      }
    } else {
      ok = false;
    }
    if (ok) {
      i = semi;
    } else {
      out += c;
    }
  }
  return out;
}

String xmlEscape(const String& text) {
  String out;
  out.reserve(text.length() + 8);
  for (int i = 0; i < (int)text.length(); i++) {
    char c = text[i];
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      default: out += c; break;
    }
  }
  return out;
}

String buildEnvelope(const String& serviceType, const String& action, const SoapArgs& args) {
  String body;
  for (size_t i = 0; i < args.size(); i++) {
    body += "<";
    body += args[i].name;
    body += ">";
    body += xmlEscape(args[i].value);
    body += "</";
    body += args[i].name;
    body += ">";
  }
  String env;
  env.reserve(220 + action.length() * 2 + serviceType.length() + body.length());
  env += "<?xml version=\"1.0\" encoding=\"utf-8\"?>";
  env += "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" ";
  env += "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">";
  env += "<s:Body><u:";
  env += action;
  env += " xmlns:u=\"";
  env += serviceType;
  env += "\">";
  env += body;
  env += "</u:";
  env += action;
  env += "></s:Body></s:Envelope>";
  return env;
}

String soapValue(const SoapValues& values, const String& name) {
  for (size_t i = 0; i < values.size(); i++) {
    if (values[i].name == name) return values[i].value;
  }
  return String();
}

// ---------------------------------------------------------------------------
// Very simple XML reader (no external library)
// ---------------------------------------------------------------------------

namespace {

struct TagScan {
  bool isElement = false;
  bool closing = false;
  bool selfClosing = false;
  size_t start = 0;
  size_t end = 0;  // index after '>'
  String local;
  String openTag;
};

struct ElemRange {
  bool found = false;
  size_t openStart = 0;
  size_t contentStart = 0;
  size_t contentEnd = 0;
  size_t closeEnd = 0;
  bool selfClosing = false;
  String local;
  String openTag;
};

TagScan scanTag(const String& xml, size_t pos) {
  TagScan r;
  r.start = pos;
  size_t len = (size_t)xml.length();
  if (pos >= len || xml[pos] != '<') {
    r.end = pos;
    return r;
  }
  size_t p = pos + 1;
  if (p < len && xml[p] == '?') {
    int e = xml.indexOf("?>", (unsigned int)(p + 1));
    r.end = (e < 0) ? len : (size_t)e + 2;
    return r;
  }
  if (p + 2 < len && xml[p] == '!' && xml[p + 1] == '-' && xml[p + 2] == '-') {
    int e = xml.indexOf("-->", (unsigned int)(p + 3));
    r.end = (e < 0) ? len : (size_t)e + 3;
    return r;
  }
  if (p < len && xml[p] == '!') {
    int e = xml.indexOf('>', (unsigned int)(p + 1));
    r.end = (e < 0) ? len : (size_t)e + 1;
    return r;
  }
  bool closing = (p < len && xml[p] == '/');
  if (closing) p++;
  size_t nameStart = p;
  while (p < len && isNameChar(xml[p])) p++;
  if (p == nameStart) {
    int e = xml.indexOf('>', (unsigned int)(pos + 1));
    r.end = (e < 0) ? len : (size_t)e + 1;
    return r;
  }
  String name = xml.substring((unsigned int)nameStart, (unsigned int)p);
  int colon = name.indexOf(':');
  r.local = (colon >= 0) ? name.substring(colon + 1) : name;
  char quote = 0;
  size_t e = p;
  for (; e < len; e++) {
    char c = xml[e];
    if (quote) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '>') {
      break;
    }
  }
  if (e >= len) {
    r.end = len;
    return r;
  }
  r.end = e + 1;
  r.isElement = true;
  r.closing = closing;
  r.selfClosing = (!closing && e > pos && xml[e - 1] == '/');
  r.openTag = xml.substring((unsigned int)pos, (unsigned int)e + 1);
  return r;
}

bool findElement(const String& xml, const String& localName, size_t from, ElemRange& out) {
  size_t len = (size_t)xml.length();
  size_t p = from;
  while (p < len) {
    int idx = xml.indexOf('<', (unsigned int)p);
    if (idx < 0) return false;
    TagScan t = scanTag(xml, (size_t)idx);
    if (!t.isElement) {
      p = (t.end > (size_t)idx) ? t.end : (size_t)idx + 1;
      continue;
    }
    if (t.closing || t.local != localName) {
      p = t.end;
      continue;
    }
    out.found = true;
    out.openStart = t.start;
    out.local = t.local;
    out.openTag = t.openTag;
    out.selfClosing = t.selfClosing;
    out.contentStart = t.end;
    if (t.selfClosing) {
      out.contentEnd = t.end;
      out.closeEnd = t.end;
      return true;
    }
    int depth = 1;
    size_t q = t.end;
    while (q < len) {
      int nidx = xml.indexOf('<', (unsigned int)q);
      if (nidx < 0) return false;
      TagScan u = scanTag(xml, (size_t)nidx);
      if (u.isElement && u.local == localName) {
        if (u.closing) {
          depth--;
          if (depth == 0) {
            out.contentEnd = (size_t)nidx;
            out.closeEnd = u.end;
            return true;
          }
        } else if (!u.selfClosing) {
          depth++;
        }
      }
      q = (u.end > (size_t)nidx) ? u.end : (size_t)nidx + 1;
    }
    return false;
  }
  return false;
}

/// Next opening tag with its element (starting at from).
bool nextElement(const String& xml, size_t from, ElemRange& out) {
  size_t len = (size_t)xml.length();
  size_t p = from;
  while (p < len) {
    int idx = xml.indexOf('<', (unsigned int)p);
    if (idx < 0) return false;
    TagScan t = scanTag(xml, (size_t)idx);
    if (!t.isElement || t.closing) {
      p = (t.end > (size_t)idx) ? t.end : (size_t)idx + 1;
      continue;
    }
    return findElement(xml, t.local, (size_t)idx, out);
  }
  return false;
}

String getAttr(const String& openTag, const String& attrName) {
  int tagLen = (int)openTag.length();
  int pos = 0;
  while (pos < tagLen) {
    int idx = openTag.indexOf(attrName, (unsigned int)pos);
    if (idx < 0) return String();
    if (idx > 0 && !isSpaceChar(openTag[idx - 1])) {
      pos = idx + 1;
      continue;
    }
    int p = idx + (int)attrName.length();
    while (p < tagLen && isSpaceChar(openTag[p])) p++;
    if (p >= tagLen || openTag[p] != '=') {
      pos = idx + 1;
      continue;
    }
    p++;
    while (p < tagLen && isSpaceChar(openTag[p])) p++;
    if (p >= tagLen || (openTag[p] != '"' && openTag[p] != '\'')) return String();
    char quote = openTag[p];
    int end = openTag.indexOf(quote, (unsigned int)(p + 1));
    if (end < 0) return String();
    return decodeXml(openTag.substring(p + 1, end));
  }
  return String();
}

String childText(const String& xml, const String& localName) {
  ElemRange r;
  if (!findElement(xml, localName, 0, r)) return String();
  return trimmedCopy(decodeXml(xml.substring(r.contentStart, r.contentEnd)));
}

String hostFromUrl(const String& url) {
  int scheme = url.indexOf("://");
  int start = (scheme >= 0) ? scheme + 3 : 0;
  int slash = url.indexOf('/', start);
  String authority = (slash >= 0) ? url.substring(start, slash) : url.substring(start);
  int colon = authority.indexOf(':');
  if (colon >= 0) authority = authority.substring(0, colon);
  return authority;
}

String resolveUrl(const String& base, const String& ref) {
  if (ref.indexOf("://") >= 0) return ref;
  if (ref.startsWith("//")) {
    int schemeEnd = base.indexOf("://");
    if (schemeEnd >= 0) return base.substring(0, schemeEnd + 1) + ref;
    return ref;
  }
  int schemeEnd = base.indexOf("://");
  int originEnd = (schemeEnd >= 0) ? base.indexOf('/', schemeEnd + 3) : -1;
  String origin = (originEnd >= 0) ? base.substring(0, originEnd) : base;
  if (ref.length() > 0 && ref[0] == '/') return origin + ref;
  String b = base;
  if (!b.endsWith("/")) b += "/";
  return b + ref;
}

}  // namespace

String xmlChildText(const String& xml, const String& localName) { return childText(xml, localName); }

// ---------------------------------------------------------------------------
// SOAP answer and error
// ---------------------------------------------------------------------------

bool parseResponse(const String& action, const String& body, SoapValues& out) {
  out.clear();
  size_t len = (size_t)body.length();
  ElemRange r;
  String respName = action + "Response";
  if (!findElement(body, respName, 0, r)) return false;
  if (r.selfClosing) return true;
  size_t pos = r.contentStart;
  while (pos < r.contentEnd) {
    ElemRange child;
    if (!nextElement(body, pos, child)) break;
    if (child.openStart >= r.contentEnd) break;
    String raw = body.substring((unsigned int)child.contentStart, (unsigned int)child.contentEnd);
    SoapArg kv;
    kv.name = child.local;
    kv.value = decodeXml(raw);
    out.push_back(kv);
    pos = (child.closeEnd > pos) ? child.closeEnd : child.contentEnd + 1;
    if (pos > len) break;
  }
  (void)len;
  return true;
}

bool parseFault(const String& action, int status, const String& body, SonosError& err) {
  err = SonosError();
  err.httpStatus = status;
  bool foundAny = false;
  ElemRange codeElem;
  if (findElement(body, "errorCode", 0, codeElem)) {
    int code = -1;
    if (parseIntStrict(decodeXml(body.substring((unsigned int)codeElem.contentStart, (unsigned int)codeElem.contentEnd)), code)) {
      err.upnpCode = code;
    }
    foundAny = true;
  }
  String desc;
  ElemRange descElem;
  if (findElement(body, "errorDescription", 0, descElem)) {
    desc = decodeXml(body.substring((unsigned int)descElem.contentStart, (unsigned int)descElem.contentEnd));
    foundAny = true;
  }
  String msg = action + " failed";
  if (desc.length() > 0) {
    msg += ": ";
    msg += desc;
  }
  msg += " (HTTP " + String(status);
  if (err.upnpCode >= 0) msg += ", UPnP error " + String(err.upnpCode);
  msg += ")";
  err.message = msg;
  return foundAny;
}

// ---------------------------------------------------------------------------
// PlayMode, NowPlaying, MediaEntry, Alarm, topology and DIDL
// ---------------------------------------------------------------------------

String SonosGroup::name() const {
  String out;
  for (size_t i = 0; i < members.size(); i++) {
    if (i > 0) out += " + ";
    out += members[i].name;
  }
  return out;
}

PlayMode PlayMode::normal() { return PlayMode(); }

PlayMode PlayMode::parse(const String& value) {
  if (value == "REPEAT_ALL") {
    PlayMode m;
    m.repeat = LoopMode::All;
    return m;
  }
  if (value == "REPEAT_ONE") {
    PlayMode m;
    m.repeat = LoopMode::One;
    return m;
  }
  if (value == "SHUFFLE_NOREPEAT") {
    PlayMode m;
    m.shuffle = true;
    m.repeat = LoopMode::Off;
    return m;
  }
  if (value == "SHUFFLE") {
    PlayMode m;
    m.shuffle = true;
    m.repeat = LoopMode::All;
    return m;
  }
  if (value == "SHUFFLE_REPEAT_ONE") {
    PlayMode m;
    m.shuffle = true;
    m.repeat = LoopMode::One;
    return m;
  }
  return normal();
}

String PlayMode::sonosValue() const {
  if (!shuffle) {
    switch (repeat) {
      case LoopMode::Off: return "NORMAL";
      case LoopMode::All: return "REPEAT_ALL";
      case LoopMode::One: return "REPEAT_ONE";
    }
  } else {
    switch (repeat) {
      case LoopMode::Off: return "SHUFFLE_NOREPEAT";
      case LoopMode::All: return "SHUFFLE";
      case LoopMode::One: return "SHUFFLE_REPEAT_ONE";
    }
  }
  return "NORMAL";
}

PlayMode PlayMode::toggleShuffle() const {
  PlayMode m = *this;
  m.shuffle = !m.shuffle;
  return m;
}

PlayMode PlayMode::nextRepeat() const {
  PlayMode m = *this;
  switch (repeat) {
    case LoopMode::Off: m.repeat = LoopMode::All; break;
    case LoopMode::All: m.repeat = LoopMode::One; break;
    case LoopMode::One: m.repeat = LoopMode::Off; break;
  }
  return m;
}

bool PlayMode::operator==(const PlayMode& other) const {
  return shuffle == other.shuffle && repeat == other.repeat;
}

bool PlayMode::operator!=(const PlayMode& other) const { return !(*this == other); }

static String pad2(int v) {
  String s = String(v);
  if (s.length() < 2) s = "0" + s;
  return s;
}

int parseDuration(const String& text) {
  int len = (int)text.length();
  if (len == 0) return 0;
  long total = 0;
  int start = 0;
  while (true) {
    int colon = text.indexOf(':', (unsigned int)start);
    String part = (colon >= 0) ? text.substring(start, colon) : text.substring(start);
    int v = 0;
    if (!parseIntStrict(part, v)) return 0;
    total = total * 60 + v;
    if (colon < 0) break;
    start = colon + 1;
  }
  return (int)total;
}

String formatSeekTime(int seconds) {
  int s = seconds < 0 ? 0 : seconds;
  int h = s / 3600;
  int m = (s % 3600) / 60;
  int r = s % 60;
  return String(h) + ":" + pad2(m) + ":" + pad2(r);
}

String formatClock(int seconds) {
  String full = formatSeekTime(seconds);
  if (full.startsWith("0:")) {
    String rest = full.substring(2);
    if (rest.length() >= 3 && rest[0] == '0' && rest[1] >= '0' && rest[1] <= '9' && rest[2] == ':') {
      return rest.substring(1);
    }
    return rest;
  }
  return full;
}

int NowPlaying::positionSeconds() const { return parseDuration(relTime); }
int NowPlaying::durationSeconds() const { return parseDuration(duration); }

NowPlaying NowPlaying::parse(const String& state, const String& trackMetaData, const String& relTime,
                             const String& duration, const String& speakerBase, const String& track,
                             const String& playModeValue, const String& sleepTimer, bool crossfadeValue) {
  NowPlaying np;
  np.isPlaying = (state == "PLAYING" || state == "TRANSITIONING");

  MediaEntry entry;
  bool haveEntry = false;
  if (trackMetaData.length() > 0 && trackMetaData[0] == '<') {
    std::vector<MediaEntry> entries = parseDidl(trackMetaData);
    if (!entries.empty()) {
      entry = entries[0];
      haveEntry = true;
    }
  }

  String title = haveEntry ? entry.title : String();
  String stream;
  int start = trackMetaData.indexOf("<r:streamContent>");
  if (start >= 0) {
    start += 17;
    int end = trackMetaData.indexOf("</r:streamContent>", start);
    if (end >= 0) stream = trimmedCopy(decodeXml(trackMetaData.substring(start, end)));
  }
  if (stream.length() > 0) {
    String lowerStream = stream;
    lowerStream.toLowerCase();
    if (lowerStream.indexOf("buffer") < 0 && lowerStream.indexOf("loading") < 0 &&
        lowerStream.indexOf("connecting") < 0 && lowerStream.indexOf("connecting to") < 0) {
      title = stream;
    }
  }
  String lowerTitle = title;
  lowerTitle.toLowerCase();
  // A '?' alone is not a web address: songs with a question mark must stay.
  bool looksLikeUrl = title.indexOf("://") >= 0 ||
                      (title.indexOf('?') >= 0 && title.indexOf(' ') < 0 && title.indexOf('=') >= 0);
  if (looksLikeUrl ||
      lowerTitle.indexOf("buffer") >= 0 || lowerTitle.indexOf("loading") >= 0 ||
      lowerTitle.indexOf("connecting") >= 0) {
    title = "";
  }
  np.title = title;
  np.artist = haveEntry ? entry.artist : String();
  np.album = haveEntry ? entry.album : String();
  if (haveEntry && entry.hasAlbumArt && entry.albumArtUri.length() > 0) {
    np.hasArtUrl = true;
    np.artUrl = resolveUrl(speakerBase, entry.albumArtUri);
  }
  np.relTime = (relTime == "NOT_IMPLEMENTED") ? String() : relTime;
  np.duration = (duration == "NOT_IMPLEMENTED") ? String() : duration;
  int tn = 0;
  if (parseIntStrict(track, tn)) np.trackNumber = tn;
  np.playMode = PlayMode::parse(playModeValue);
  np.sleepSeconds = parseDuration(sleepTimer);
  np.crossfade = crossfadeValue;
  return np;
}

bool MediaEntry::isPlayable() const {
  return !isContainer && hasResUrl && mimeType.startsWith("audio/");
}

String MediaEntry::toSonosDidl() const {
  String art;
  if (hasAlbumArt) {
    art = "<upnp:albumArtURI>" + xmlEscape(albumArtUri) + "</upnp:albumArtURI>";
  }
  String out;
  out += "<DIDL-Lite xmlns:dc=\"http://purl.org/dc/elements/1.1/\" ";
  out += "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\" ";
  out += "xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\">";
  out += "<item id=\"-1\" parentID=\"-1\" restricted=\"true\">";
  out += "<dc:title>" + xmlEscape(title) + "</dc:title>";
  out += "<dc:creator>" + xmlEscape(artist) + "</dc:creator>";
  out += "<upnp:album>" + xmlEscape(album) + "</upnp:album>";
  out += art;
  out += "<upnp:class>object.item.audioItem.musicTrack</upnp:class>";
  out += "<res protocolInfo=\"http-get:*:" + xmlEscape(mimeType) + ":*\">";
  out += xmlEscape(hasResUrl ? resUrl : String());
  out += "</res>";
  out += "</item></DIDL-Lite>";
  return out;
}

static String mimeFromProtocolInfo(const String& protocolInfo) {
  int c1 = protocolInfo.indexOf(':');
  if (c1 < 0) return "application/octet-stream";
  int c2 = protocolInfo.indexOf(':', c1 + 1);
  if (c2 < 0) return "application/octet-stream";
  int c3 = protocolInfo.indexOf(':', c2 + 1);
  String mime = (c3 >= 0) ? protocolInfo.substring(c2 + 1, c3) : protocolInfo.substring(c2 + 1);
  return mime.length() > 0 ? mime : String("application/octet-stream");
}

std::vector<MediaEntry> parseDidl(const String& didl) {
  std::vector<MediaEntry> result;
  String trimmed = trimmedCopy(didl);
  if (trimmed.length() == 0) return result;
  ElemRange root;
  if (!nextElement(didl, 0, root)) return result;
  size_t pos = root.contentStart;
  while (pos < root.contentEnd) {
    ElemRange el;
    if (!nextElement(didl, pos, el)) break;
    if (el.openStart >= root.contentEnd) break;
    pos = (el.closeEnd > pos) ? el.closeEnd : el.contentEnd + 1;
    bool isContainer = (el.local == "container");
    if (!isContainer && el.local != "item") continue;
    String content = didl.substring((unsigned int)el.contentStart, (unsigned int)el.contentEnd);

    MediaEntry e;
    e.isContainer = isContainer;
    e.rawDidl = root.openTag + didl.substring((unsigned int)el.openStart,
                                               (unsigned int)el.closeEnd) + "</DIDL-Lite>";
    e.id = getAttr(el.openTag, "id");
    e.parentId = getAttr(el.openTag, "parentID");
    int cc = 0;
    if (parseIntStrict(getAttr(el.openTag, "childCount"), cc)) e.childCount = cc;

    e.title = childText(content, "title");
    String artist = childText(content, "artist");
    if (artist.length() == 0) artist = childText(content, "creator");
    e.artist = artist;
    e.album = childText(content, "album");
    String art = childText(content, "albumArtURI");
    if (art.length() > 0) {
      e.hasAlbumArt = true;
      e.albumArtUri = art;
    }
    ElemRange res;
    if (findElement(content, "res", 0, res)) {
      e.hasResUrl = true;
      e.resUrl = trimmedCopy(decodeXml(content.substring((unsigned int)res.contentStart, (unsigned int)res.contentEnd)));
      e.mimeType = mimeFromProtocolInfo(getAttr(res.openTag, "protocolInfo"));
    }
    int tn = 0;
    if (parseIntStrict(childText(content, "originalTrackNumber"), tn)) e.trackNumber = tn;
    result.push_back(e);
  }
  return result;
}

std::vector<SonosGroup> parseZoneGroupState(const String& xml) {
  std::vector<SonosGroup> groups;
  size_t len = (size_t)xml.length();
  size_t pos = 0;
  while (pos < len) {
    int idx = xml.indexOf('<', (unsigned int)pos);
    if (idx < 0) break;
    TagScan t = scanTag(xml, (size_t)idx);
    if (!t.isElement || t.closing) {
      pos = (t.end > (size_t)idx) ? t.end : (size_t)idx + 1;
      continue;
    }
    if (t.local != "ZoneGroup") {
      pos = t.end;
      continue;
    }
    ElemRange g;
    if (!findElement(xml, "ZoneGroup", (size_t)idx, g)) break;
    pos = (g.closeEnd > (size_t)idx) ? g.closeEnd : (size_t)idx + 1;

    String coordId = getAttr(g.openTag, "Coordinator");
    SonosRoom coordinator;
    bool haveCoord = false;
    std::vector<SonosRoom> others;

    size_t cpos = g.contentStart;
    while (cpos < g.contentEnd) {
      ElemRange m;
      if (!nextElement(xml, cpos, m)) break;
      if (m.openStart >= g.contentEnd) break;
      cpos = (m.closeEnd > cpos) ? m.closeEnd : m.contentEnd + 1;
      if (m.local != "ZoneGroupMember") continue;
      String loc = getAttr(m.openTag, "Location");
      String uuid = getAttr(m.openTag, "UUID");
      if (loc.length() == 0 || uuid.length() == 0) continue;
      String host = hostFromUrl(loc);
      if (host.length() == 0) continue;
      String zname = getAttr(m.openTag, "ZoneName");
      if (zname.length() == 0) zname = uuid;
      SonosRoom room;
      room.uuid = uuid;
      room.name = zname;
      room.host = host;
      if (uuid == coordId) {
        coordinator = room;
        haveCoord = true;
      } else if (getAttr(m.openTag, "Invisible") != "1") {
        others.push_back(room);
      }
    }
    if (!haveCoord) continue;

    std::vector<SonosRoom> filtered;
    for (size_t i = 0; i < others.size(); i++) {
      if (others[i].name != coordinator.name) filtered.push_back(others[i]);
    }
    std::sort(filtered.begin(), filtered.end(),
              [](const SonosRoom& a, const SonosRoom& b) { return a.name.compareTo(b.name) < 0; });

    SonosGroup grp;
    grp.coordinator = coordinator;
    grp.members.push_back(coordinator);
    for (size_t i = 0; i < filtered.size(); i++) grp.members.push_back(filtered[i]);
    groups.push_back(grp);
  }
  std::sort(groups.begin(), groups.end(),
            [](const SonosGroup& a, const SonosGroup& b) { return a.name().compareTo(b.name()) < 0; });
  return groups;
}

String SonosAlarm::time() const {
  return startTime.length() >= 5 ? startTime.substring(0, 5) : startTime;
}

String SonosAlarm::recurrenceText() const {
  if (recurrence == "DAILY") return "Elke dag";
  if (recurrence == "WEEKDAYS") return "Weekdagen";
  if (recurrence == "WEEKENDS") return "Weekend";
  if (recurrence == "ONCE") return "Eenmalig";
  return recurrence;
}

String SonosAlarm::sourceTitle() const {
  if (programUri.startsWith("x-rincon-buzzer")) return tr("Sonos chime");
  std::vector<MediaEntry> entries = parseDidl(programMetaData);
  String title = entries.empty() ? String() : entries[0].title;
  return title.length() == 0 ? String(tr("Unknown source")) : title;
}

SonosAlarm SonosAlarm::withEnabled(bool on) const {
  SonosAlarm a = *this;
  a.enabled = on;
  return a;
}

SonosAlarm SonosAlarm::withProgram(const String& uri, const String& metaData) const {
  SonosAlarm a = *this;
  a.programUri = uri;
  a.programMetaData = metaData;
  return a;
}

SoapArgs SonosAlarm::toArgs() const {
  SoapArgs args;
  args.push_back(SoapArg{"StartLocalTime", startTime});
  args.push_back(SoapArg{"Duration", duration});
  args.push_back(SoapArg{"Recurrence", recurrence});
  args.push_back(SoapArg{"Enabled", enabled ? "1" : "0"});
  args.push_back(SoapArg{"RoomUUID", roomUuid});
  args.push_back(SoapArg{"ProgramURI", programUri});
  args.push_back(SoapArg{"ProgramMetaData", programMetaData});
  args.push_back(SoapArg{"PlayMode", playMode});
  args.push_back(SoapArg{"Volume", String(volume)});
  args.push_back(SoapArg{"IncludeLinkedZones", includeLinkedZones ? "1" : "0"});
  return args;
}

std::vector<SonosAlarm> parseAlarms(const String& xml) {
  std::vector<SonosAlarm> alarms;
  String trimmed = trimmedCopy(xml);
  if (trimmed.length() == 0) return alarms;
  size_t len = (size_t)xml.length();
  size_t pos = 0;
  while (pos < len) {
    int idx = xml.indexOf('<', (unsigned int)pos);
    if (idx < 0) break;
    TagScan t = scanTag(xml, (size_t)idx);
    if (!t.isElement || t.closing) {
      pos = (t.end > (size_t)idx) ? t.end : (size_t)idx + 1;
      continue;
    }
    pos = (t.end > (size_t)idx) ? t.end : (size_t)idx + 1;
    if (t.local != "Alarm") continue;
    SonosAlarm a;
    a.id = getAttr(t.openTag, "ID");
    a.startTime = getAttr(t.openTag, "StartTime");
    a.duration = getAttr(t.openTag, "Duration");
    a.recurrence = getAttr(t.openTag, "Recurrence");
    a.enabled = getAttr(t.openTag, "Enabled") == "1";
    a.roomUuid = getAttr(t.openTag, "RoomUUID");
    a.programUri = getAttr(t.openTag, "ProgramURI");
    a.programMetaData = getAttr(t.openTag, "ProgramMetaData");
    String pm = getAttr(t.openTag, "PlayMode");
    a.playMode = pm.length() > 0 ? pm : String("NORMAL");
    int vol = 20;
    if (parseIntStrict(getAttr(t.openTag, "Volume"), vol)) {
      a.volume = vol;
    } else {
      a.volume = 20;
    }
    a.includeLinkedZones = getAttr(t.openTag, "IncludeLinkedZones") == "1";
    alarms.push_back(a);
  }
  return alarms;
}

String savedQueueMetaData(const String& id, const String& title) {
  String out;
  out += "<DIDL-Lite xmlns:dc=\"http://purl.org/dc/elements/1.1/\" ";
  out += "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\" ";
  out += "xmlns:r=\"urn:schemas-rinconnetworks-com:metadata-1-0/\" ";
  out += "xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\">";
  out += "<item id=\"" + id + "\" parentID=\"SQ:\" restricted=\"true\">";
  out += "<dc:title>" + xmlEscape(title) + "</dc:title>";
  out += "<upnp:class>object.container.playlistContainer</upnp:class>";
  out += "<desc id=\"cdudn\" nameSpace=\"urn:schemas-rinconnetworks-com:metadata-1-0/\">";
  out += "RINCON_AssociatedZPUDN</desc>";
  out += "</item></DIDL-Lite>";
  return out;
}

// ---------------------------------------------------------------------------
// Network: SSDP and HTTP
// ---------------------------------------------------------------------------

struct SsdpHeader {
  String name;
  String value;
};

static bool parseSsdpMessage(const String& text, SsdpResponse& out) {
  SsdpHeader headers[64];
  int count = 0;
  int start = 0;
  int len = (int)text.length();
  while (start < len && count < 64) {
    int nl = text.indexOf('\n', (unsigned int)start);
    String line = (nl >= 0) ? text.substring(start, nl) : text.substring(start);
    if (line.endsWith("\r")) line.remove(line.length() - 1);
    int colon = line.indexOf(':');
    if (colon > 0) {
      String key = line.substring(0, colon);
      key.toLowerCase();
      if (key.length() > 0) {
        headers[count].name = key;
        headers[count].value = trimmedCopy(line.substring(colon + 1));
        count++;
      }
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  String location;
  String server;
  for (int i = 0; i < count; i++) {
    if (headers[i].name == "location") location = headers[i].value;
    if (headers[i].name == "server") server = headers[i].value;
  }
  if (location.length() == 0) return false;
  String host = hostFromUrl(location);
  if (host.length() == 0) return false;
  out.location = location;
  out.server = server;
  out.host = host;
  return true;
}

static bool waitAvailable(WiFiClient& client, unsigned long deadline) {
  while (millis() < deadline) {
    if (client.available() > 0) return true;
    if (!client.connected()) return client.available() > 0;
    delay(1);
  }
  return client.available() > 0;
}

static bool readLine(WiFiClient& client, String& line, unsigned long deadline) {
  line = "";
  while (millis() <= deadline) {
    if (client.available() > 0) {
      int v = client.read();
      if (v < 0) continue;
      if (v == '\n') {
        if (line.endsWith("\r")) line.remove(line.length() - 1);
        return true;
      }
      line += (char)v;
      if (line.length() > 8192) return false;
    } else if (!client.connected()) {
      return line.length() > 0;
    } else {
      delay(1);
    }
  }
  return false;
}

static bool readChunkedBody(WiFiClient& client, String& body, unsigned long deadline) {
  while (true) {
    String sizeLine;
    if (!readLine(client, sizeLine, deadline)) return false;
    int semicolon = sizeLine.indexOf(';');
    String hexPart = trimmedCopy(semicolon >= 0 ? sizeLine.substring(0, semicolon) : sizeLine);
    if (hexPart.length() == 0) return false;
    long size = strtol(hexPart.c_str(), nullptr, 16);
    if (size < 0) return false;
    if (size == 0) {
      String trailer;
      while (readLine(client, trailer, deadline)) {
        if (trailer.length() == 0) break;
      }
      return true;
    }
    long got = 0;
    while (got < size) {
      if (millis() > deadline) return false;
      int avail = client.available();
      if (avail > 0) {
        uint8_t buf[256];
        long want = (long)avail;
        if (want > (long)sizeof(buf)) want = (long)sizeof(buf);
        if (want > size - got) want = size - got;
        int n = client.read(buf, (size_t)want);
        for (int i = 0; i < n; i++) body += (char)buf[i];
        got += n;
      } else if (!client.connected()) {
        return false;
      } else {
        delay(1);
      }
    }
    String crlf;
    if (!readLine(client, crlf, deadline)) return false;
  }
}

SonosClient::SonosClient(const String& host, uint16_t port, uint32_t timeoutMs)
    : _host(host), _port(port), _timeoutMs(timeoutMs) {}

void SonosClient::setHost(const String& host) { _host = host; }

std::vector<SsdpResponse> SonosClient::ssdpSearch(const String& searchTarget, uint32_t timeoutMs) {
  std::vector<SsdpResponse> found;
  WiFiUDP udp;
  if (!udp.begin(1900)) {
    if (!udp.begin(0)) return found;
  }
  String msg;
  msg += "M-SEARCH * HTTP/1.1\r\n";
  msg += "HOST: 239.255.255.250:1900\r\n";
  msg += "MAN: \"ssdp:discover\"\r\n";
  msg += "MX: 2\r\n";
  msg += "ST: " + searchTarget + "\r\n\r\n";
  IPAddress multicast(239, 255, 255, 250);

  unsigned long firstWaitEnd = millis() + 600;
  bool sentFirst = false;
  bool sentSecond = false;
  unsigned long secondWaitEnd = 0;

  while (true) {
    unsigned long now = millis();
    if (!sentFirst) {
      udp.beginPacket(multicast, 1900);
      udp.write((const uint8_t*)msg.c_str(), msg.length());
      udp.endPacket();
      sentFirst = true;
      firstWaitEnd = now + 600;
    }
    if (sentFirst && !sentSecond && now >= firstWaitEnd) {
      udp.beginPacket(multicast, 1900);
      udp.write((const uint8_t*)msg.c_str(), msg.length());
      udp.endPacket();
      sentSecond = true;
      secondWaitEnd = now + timeoutMs;
    }
    int packetSize = udp.parsePacket();
    if (packetSize > 0) {
      char buf[1024];
      int n = udp.read(buf, sizeof(buf) - 1);
      if (n > 0) {
        buf[n] = 0;
        SsdpResponse resp;
        if (parseSsdpMessage(String(buf), resp)) {
          bool duplicate = false;
          for (size_t i = 0; i < found.size(); i++) {
            if (found[i].location == resp.location) {
              duplicate = true;
              break;
            }
          }
          if (!duplicate) found.push_back(resp);
        }
      }
      continue;
    }
    if (sentSecond && now >= secondWaitEnd) break;
    if (sentSecond) {
      delay(2);
    } else {
      delay(1);
    }
  }
  udp.stop();
  return found;
}

std::vector<String> SonosClient::discoverHosts(uint32_t ssdpTimeoutMs) {
  std::vector<String> hosts;
  std::vector<SsdpResponse> found = ssdpSearch("urn:schemas-upnp-org:device:ZonePlayer:1", ssdpTimeoutMs);
  for (size_t i = 0; i < found.size(); i++) {
    bool exists = false;
    for (size_t j = 0; j < hosts.size(); j++) {
      if (hosts[j] == found[i].host) {
        exists = true;
        break;
      }
    }
    if (!exists) hosts.push_back(found[i].host);
  }
  return hosts;
}

/// Some routers block the search message between wifi and cable. Then we knock on
/// port 1400 of every address in the network, which takes half a minute at most.
bool SonosClient::scanNetwork(std::vector<SonosGroup>& groups, String& host) {
  String own = WiFi.localIP().toString();
  String prefix = own.substring(0, own.lastIndexOf('.') + 1);
  for (int i = 1; i < 255 && WiFi.status() == WL_CONNECTED; i++) {
    host = prefix + String(i);
    if (host == own) continue;
    WiFiClient door;
    bool open = door.connect(host.c_str(), kSonosPort, 120);
    door.stop();
    if (!open) continue;
    SonosClient c(host, kSonosPort, 3000);
    if (c.getGroups(groups) && !groups.empty()) return true;
  }
  return false;
}

bool SonosClient::discoverGroups(std::vector<SonosGroup>& groups, String* chosenHost, SonosError* err,
                                 uint32_t ssdpTimeoutMs) {
  if (chosenHost != nullptr) *chosenHost = String();
  if (err != nullptr) *err = SonosError();
  std::vector<String> hosts = discoverHosts(ssdpTimeoutMs);
  SonosError lastErr;
  for (size_t i = 0; i < hosts.size(); i++) {
    SonosClient c(hosts[i]);
    SonosError e;
    std::vector<SonosGroup> result;
    if (c.getGroups(result, &e)) {
      groups = result;
      if (chosenHost != nullptr) *chosenHost = hosts[i];
      return true;
    }
    lastErr = e;
  }
  String host;
  if (scanNetwork(groups, host)) {
    if (chosenHost != nullptr) *chosenHost = host;
    return true;
  }
  if (err != nullptr) {
    if (lastErr.none()) {
      err->message = "No Sonos speaker found";
    } else {
      *err = lastErr;
    }
  }
  return false;
}

bool SonosClient::soapCall(const String& controlPath, const String& serviceType, const String& action,
                           const SoapArgs& args, SoapValues& out, SonosError* err) {
  out.clear();
  if (err != nullptr) *err = SonosError();
  if (_host.length() == 0) {
    if (err != nullptr) err->message = action + ": no speaker address set";
    return false;
  }

  String body = buildEnvelope(serviceType, action, args);
  String request;
  request.reserve(300 + controlPath.length() + _host.length() + serviceType.length() + action.length() +
                  body.length());
  request += "POST " + controlPath + " HTTP/1.1\r\n";
  request += "Host: " + _host + ":" + String(_port) + "\r\n";
  request += "Content-Type: text/xml; charset=\"utf-8\"\r\n";
  request += "SOAPACTION: \"" + serviceType + "#" + action + "\"\r\n";
  request += "Content-Length: " + String((unsigned int)body.length()) + "\r\n";
  request += "Connection: close\r\n\r\n";
  request += body;

  WiFiClient client;
  unsigned long deadline = millis() + _timeoutMs;
  if (!client.connect(_host.c_str(), (uint16_t)_port, (int32_t)_timeoutMs)) {
    if (err != nullptr) {
      err->message = action + ": cannot connect to " + _host + ":" + String(_port);
    }
    return false;
  }

  // Send the request.
  unsigned int sent = 0;
  while (sent < request.length()) {
    if (millis() > deadline) {
      client.stop();
      if (err != nullptr) err->message = action + ": time-out na " + String(_timeoutMs / 1000) + " s";
      return false;
    }
    size_t n = client.write((const uint8_t*)request.c_str() + sent, request.length() - sent);
    if (n == 0) {
      delay(1);
    } else {
      sent += (unsigned int)n;
    }
  }

  String statusLine;
  if (!readLine(client, statusLine, deadline)) {
    client.stop();
    if (err != nullptr) err->message = action + ": time-out na " + String(_timeoutMs / 1000) + " s";
    return false;
  }
  int sp1 = statusLine.indexOf(' ');
  int sp2 = (sp1 >= 0) ? statusLine.indexOf(' ', sp1 + 1) : -1;
  int status = 0;
  if (sp1 >= 0) {
    String codeText = (sp2 > sp1) ? statusLine.substring(sp1 + 1, sp2) : statusLine.substring(sp1 + 1);
    status = codeText.toInt();
  }
  if (status <= 0) {
    client.stop();
    if (err != nullptr) err->message = action + ": invalid answer from the speaker";
    return false;
  }

  long contentLength = -1;
  bool chunked = false;
  while (true) {
    String line;
    if (!readLine(client, line, deadline)) {
      client.stop();
      if (err != nullptr) err->message = action + ": time-out na " + String(_timeoutMs / 1000) + " s";
      return false;
    }
    if (line.length() == 0) break;
    int colon = line.indexOf(':');
    if (colon <= 0) continue;
    String key = line.substring(0, colon);
    key.toLowerCase();
    String value = trimmedCopy(line.substring(colon + 1));
    if (key == "content-length") {
      contentLength = value.toInt();
    } else if (key == "transfer-encoding") {
      String lower = value;
      lower.toLowerCase();
      if (lower.indexOf("chunked") >= 0) chunked = true;
    }
  }

  String responseBody;
  if (contentLength >= 0) {
    responseBody.reserve((unsigned int)contentLength + 16);
    while ((long)responseBody.length() < contentLength) {
      if (millis() > deadline) {
        client.stop();
        if (err != nullptr) err->message = action + ": time-out na " + String(_timeoutMs / 1000) + " s";
        return false;
      }
      if (!waitAvailable(client, deadline)) break;
      int avail = client.available();
      if (avail > 0) {
        uint8_t buf[512];
        long want = (long)avail;
        if (want > (long)sizeof(buf)) want = (long)sizeof(buf);
        if (want > contentLength - (long)responseBody.length()) want = contentLength - (long)responseBody.length();
        int n = client.read(buf, (size_t)want);
        for (int i = 0; i < n; i++) responseBody += (char)buf[i];
      }
    }
    if ((long)responseBody.length() < contentLength) {
      client.stop();
      if (err != nullptr) {
        err->message = action + ": incomplete answer (" + String(responseBody.length()) + "/" +
                       String(contentLength) + " bytes)";
      }
      return false;
    }
  } else if (chunked) {
    if (!readChunkedBody(client, responseBody, deadline)) {
      client.stop();
      if (err != nullptr) err->message = action + ": timeout or invalid chunked answer";
      return false;
    }
  } else {
    while (millis() < deadline) {
      if (client.available() > 0) {
        uint8_t buf[512];
        int n = client.read(buf, sizeof(buf));
        for (int i = 0; i < n; i++) responseBody += (char)buf[i];
      } else if (!client.connected()) {
        break;
      } else {
        delay(1);
      }
    }
  }
  client.stop();

  if (status != 200) {
    SonosError fault;
    if (!parseFault(action, status, responseBody, fault)) {
      fault = SonosError();
      fault.httpStatus = status;
      fault.message = action + " failed (HTTP " + String(status) + ")";
    }
    if (err != nullptr) *err = fault;
    return false;
  }

  if (!parseResponse(action, responseBody, out)) {
    if (err != nullptr) err->message = "Unexpected answer to " + action;
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

bool SonosClient::_av(const String& action, const SoapArgs& args, SoapValues& out, SonosError* err) {
  SoapArgs full;
  full.push_back(SoapArg{"InstanceID", "0"});
  for (size_t i = 0; i < args.size(); i++) full.push_back(args[i]);
  return soapCall(kAvPath, kAvService, action, full, out, err);
}

bool SonosClient::_avSimple(const String& action, const SoapArgs& args, SonosError* err) {
  SoapValues out;
  return _av(action, args, out, err);
}

bool SonosClient::_rc(const String& action, const SoapArgs& args, SoapValues& out, SonosError* err) {
  SoapArgs full;
  full.push_back(SoapArg{"InstanceID", "0"});
  for (size_t i = 0; i < args.size(); i++) full.push_back(args[i]);
  return soapCall(kRcPath, kRcService, action, full, out, err);
}

bool SonosClient::_rcSimple(const String& action, const SoapArgs& args, SonosError* err) {
  SoapValues out;
  return _rc(action, args, out, err);
}

bool SonosClient::getGroups(std::vector<SonosGroup>& groups, SonosError* err) {
  SoapValues out;
  if (!soapCall(kTopologyPath, kTopologyService, "GetZoneGroupState", SoapArgs(), out, err)) return false;
  bool found = false;
  String value;
  for (size_t i = 0; i < out.size(); i++) {
    if (out[i].name == "ZoneGroupState") {
      value = out[i].value;
      found = true;
      break;
    }
  }
  if (!found) {
    if (err != nullptr) err->message = "GetZoneGroupState returned no ZoneGroupState";
    return false;
  }
  groups = parseZoneGroupState(value);
  return true;
}

bool SonosClient::play(SonosError* err) { return _avSimple("Play", {SoapArg{"Speed", "1"}}, err); }

bool SonosClient::pause(SonosError* err) { return _avSimple("Pause", SoapArgs(), err); }

bool SonosClient::stop(SonosError* err) { return _avSimple("Stop", SoapArgs(), err); }

bool SonosClient::next(SonosError* err) { return _avSimple("Next", SoapArgs(), err); }

bool SonosClient::previous(SonosError* err) { return _avSimple("Previous", SoapArgs(), err); }

bool SonosClient::_addToQueue(const MediaEntry& track, SonosError* err) {
  return _avSimple("AddURIToQueue",
                   {SoapArg{"EnqueuedURI", track.hasResUrl ? track.resUrl : String()},
                    SoapArg{"EnqueuedURIMetaData", track.toSonosDidl()},
                    SoapArg{"DesiredFirstTrackNumberEnqueued", "0"},
                    SoapArg{"EnqueueAsNext", "0"}},
                   err);
}

bool SonosClient::playTracks(const SonosRoom& coordinator, const std::vector<MediaEntry>& tracks,
                             SonosError* err) {
  if (tracks.empty()) return true;
  if (!_avSimple("RemoveAllTracksFromQueue", SoapArgs(), err)) return false;
  if (!_addToQueue(tracks[0], err)) return false;
  String queueUri = String("x-rincon-queue:") + coordinator.uuid + "#0";
  if (!_avSimple("SetAVTransportURI",
                 {SoapArg{"CurrentURI", queueUri}, SoapArg{"CurrentURIMetaData", ""}}, err))
    return false;
  if (!seekTrack(1, err)) return false;
  if (!play(err)) return false;
  for (size_t i = 1; i < tracks.size(); i++) {
    if (!_addToQueue(tracks[i], err)) return false;
  }
  return true;
}

bool SonosClient::enqueue(const std::vector<MediaEntry>& tracks, SonosError* err) {
  for (size_t i = 0; i < tracks.size(); i++) {
    if (!_addToQueue(tracks[i], err)) return false;
  }
  return true;
}

bool SonosClient::getTransportInfo(String& state, SonosError* err) {
  SoapValues out;
  if (!_av("GetTransportInfo", SoapArgs(), out, err)) return false;
  state = soapValue(out, "CurrentTransportState");
  return true;
}

bool SonosClient::getTransportSettings(PlayMode& playMode, SonosError* err) {
  SoapValues out;
  if (!_av("GetTransportSettings", SoapArgs(), out, err)) return false;
  playMode = PlayMode::parse(soapValue(out, "PlayMode"));
  return true;
}

bool SonosClient::getPositionInfo(String& trackMetaData, String& relTime, String& duration, int& track,
                                  SonosError* err) {
  SoapValues out;
  if (!_av("GetPositionInfo", SoapArgs(), out, err)) return false;
  trackMetaData = soapValue(out, "TrackMetaData");
  relTime = soapValue(out, "RelTime");
  duration = soapValue(out, "TrackDuration");
  int tn = 0;
  if (parseIntStrict(soapValue(out, "Track"), tn)) {
    track = tn;
  } else {
    track = 0;
  }
  return true;
}

bool SonosClient::getMediaInfo(String& currentUri, SonosError* err) {
  SoapValues out;
  if (!_av("GetMediaInfo", SoapArgs(), out, err)) return false;
  currentUri = soapValue(out, "CurrentURI");
  return true;
}

bool SonosClient::getMediaTitle(String& currentUri, String& title, SonosError* err) {
  SoapValues out;
  if (!_av("GetMediaInfo", SoapArgs(), out, err)) return false;
  currentUri = soapValue(out, "CurrentURI");
  title = childText(soapValue(out, "CurrentURIMetaData"), "title");
  return true;
}

bool SonosClient::getCrossfadeMode(bool& on, SonosError* err) {
  SoapValues out;
  if (!_av("GetCrossfadeMode", SoapArgs(), out, err)) return false;
  on = (soapValue(out, "CrossfadeMode") == "1");
  return true;
}

bool SonosClient::getRemainingSleepTimerDuration(int& seconds, SonosError* err) {
  SoapValues out;
  if (!_av("GetRemainingSleepTimerDuration", SoapArgs(), out, err)) return false;
  seconds = parseDuration(soapValue(out, "RemainingSleepTimerDuration"));
  return true;
}

bool SonosClient::nowPlaying(NowPlaying& out, SonosError* err) {
  SoapValues transport, position, settings, sleep, crossfade;
  if (!_av("GetTransportInfo", SoapArgs(), transport, err)) return false;
  if (!_av("GetPositionInfo", SoapArgs(), position, err)) return false;
  if (!_av("GetTransportSettings", SoapArgs(), settings, err)) return false;
  if (!_av("GetRemainingSleepTimerDuration", SoapArgs(), sleep, err)) return false;
  if (!_av("GetCrossfadeMode", SoapArgs(), crossfade, err)) return false;
  String speakerBase = "http://" + _host + ":" + String(_port) + "/";
  out = NowPlaying::parse(soapValue(transport, "CurrentTransportState"), soapValue(position, "TrackMetaData"),
                          soapValue(position, "RelTime"), soapValue(position, "TrackDuration"), speakerBase,
                          soapValue(position, "Track"), soapValue(settings, "PlayMode"),
                          soapValue(sleep, "RemainingSleepTimerDuration"),
                          soapValue(crossfade, "CrossfadeMode") == "1");
  return true;
}

bool SonosClient::setSleepTimer(int seconds, SonosError* err) {
  String duration;
  if (seconds >= 0) {
    int h = seconds / 3600;
    int m = (seconds % 3600) / 60;
    int s = seconds % 60;
    duration = pad2(h) + ":" + pad2(m) + ":" + pad2(s);
  }
  return _avSimple("ConfigureSleepTimer", {SoapArg{"NewSleepTimerDuration", duration}}, err);
}

bool SonosClient::setCrossfade(bool on, SonosError* err) {
  return _avSimple("SetCrossfadeMode", {SoapArg{"CrossfadeMode", on ? "1" : "0"}}, err);
}

bool SonosClient::setPlayMode(PlayMode mode, SonosError* err) {
  return _avSimple("SetPlayMode", {SoapArg{"NewPlayMode", mode.sonosValue()}}, err);
}

bool SonosClient::seekTime(int seconds, SonosError* err) {
  return _avSimple("Seek", {SoapArg{"Unit", "REL_TIME"}, SoapArg{"Target", formatSeekTime(seconds)}}, err);
}

bool SonosClient::seekTrack(int trackNumber, SonosError* err) {
  return _avSimple("Seek", {SoapArg{"Unit", "TRACK_NR"}, SoapArg{"Target", String(trackNumber)}}, err);
}

bool SonosClient::setAvTransportUri(const String& currentUri, const String& metaData, SonosError* err) {
  return _avSimple("SetAVTransportURI",
                   {SoapArg{"CurrentURI", currentUri}, SoapArg{"CurrentURIMetaData", metaData}}, err);
}

bool SonosClient::addUriToQueue(const MediaEntry& track, SonosError* err) {
  return _addToQueue(track, err);
}

bool SonosClient::playQueueTrack(const SonosRoom& coordinator, int number, SonosError* err) {
  SoapValues media;
  if (!_av("GetMediaInfo", SoapArgs(), media, err)) return false;
  String queueUri = String("x-rincon-queue:") + coordinator.uuid + "#0";
  if (soapValue(media, "CurrentURI") != queueUri) {
    if (!setAvTransportUri(queueUri, "", err)) return false;
  }
  if (!seekTrack(number, err)) return false;
  return play(err);
}

bool SonosClient::queue(QueuePage& out, SonosError* err, int start, int count) {
  SoapArgs args;
  args.push_back(SoapArg{"ObjectID", "Q:0"});
  args.push_back(SoapArg{"BrowseFlag", "BrowseDirectChildren"});
  args.push_back(SoapArg{"Filter", "*"});
  args.push_back(SoapArg{"StartingIndex", String(start)});
  args.push_back(SoapArg{"RequestedCount", String(count)});
  args.push_back(SoapArg{"SortCriteria", ""});
  SoapValues values;
  if (!soapCall(kContentDirPath, kContentDirService, "Browse", args, values, err)) return false;
  out.entries = parseDidl(soapValue(values, "Result"));
  int total = 0;
  if (!parseIntStrict(soapValue(values, "TotalMatches"), total)) total = 0;
  out.total = total;
  String uid = soapValue(values, "UpdateID");
  out.updateId = uid.length() > 0 ? uid : String("0");
  return true;
}

bool SonosClient::_browseSpeaker(const String& objectId, int start, int requested,
                                 std::vector<MediaEntry>& entries, int& total, SonosError* err) {
  SoapArgs args;
  args.push_back(SoapArg{"ObjectID", objectId});
  args.push_back(SoapArg{"BrowseFlag", "BrowseDirectChildren"});
  args.push_back(SoapArg{"Filter", "*"});
  args.push_back(SoapArg{"StartingIndex", String(start)});
  args.push_back(SoapArg{"RequestedCount", String(requested)});
  args.push_back(SoapArg{"SortCriteria", ""});
  SoapValues values;
  if (!soapCall(kContentDirPath, kContentDirService, "Browse", args, values, err)) return false;
  entries = parseDidl(soapValue(values, "Result"));
  int t = 0;
  if (!parseIntStrict(soapValue(values, "TotalMatches"), t)) t = 0;
  total = t;
  return true;
}

bool SonosClient::_browseAll(const String& objectId, std::vector<MediaEntry>& out, SonosError* err) {
  out.clear();
  while (true) {
    std::vector<MediaEntry> page;
    int total = 0;
    if (!_browseSpeaker(objectId, (int)out.size(), 100, page, total, err)) return false;
    for (size_t i = 0; i < page.size(); i++) out.push_back(page[i]);
    if (page.empty() || (int)out.size() >= total) break;
  }
  return true;
}

bool SonosClient::savedPlaylists(std::vector<MediaEntry>& out, SonosError* err) {
  return _browseAll("SQ:", out, err);
}

bool SonosClient::favorites(std::vector<MediaEntry>& out, SonosError* err) {
  return _browseAll("FV:2", out, err);
}

bool SonosClient::playFavorite(const MediaEntry& favorite, SonosError* err) {
  if (favorite.isContainer || !favorite.hasResUrl || favorite.resUrl.length() == 0) {
    if (err != nullptr) err->message = "This favorite cannot be played directly";
    return false;
  }
  // Sonos keeps the right metadata of a favorite in r:resMD.
  String meta = childText(favorite.rawDidl, "resMD");
  bool ok = meta.length() > 0 && setAvTransportUri(favorite.resUrl, meta, err);
  if (!ok) ok = setAvTransportUri(favorite.resUrl, favorite.rawDidl, err);
  if (!ok) return false;
  return play(err);
}

bool SonosClient::playContainer(const SonosRoom& coordinator, const String& uri, const String& metaData,
                                SonosError* err) {
  if (!_avSimple("RemoveAllTracksFromQueue", SoapArgs(), err)) return false;
  if (!_avSimple("AddURIToQueue",
                 {SoapArg{"EnqueuedURI", uri}, SoapArg{"EnqueuedURIMetaData", metaData},
                  SoapArg{"DesiredFirstTrackNumberEnqueued", "0"}, SoapArg{"EnqueueAsNext", "0"}},
                 err))
    return false;
  String queueUri = String("x-rincon-queue:") + coordinator.uuid + "#0";
  if (!setAvTransportUri(queueUri, "", err)) return false;
  return play(err);
}

bool SonosClient::playlistPage(const String& id, int start, int count, std::vector<MediaEntry>& out, int& total,
                               SonosError* err) {
  return _browseSpeaker(id, start, count, out, total, err);
}

bool SonosClient::savedPlaylistUris(const String& id, std::vector<String>& out, SonosError* err) {
  out.clear();
  std::vector<MediaEntry> all;
  if (!_browseAll(id, all, err)) return false;
  for (size_t i = 0; i < all.size(); i++) {
    if (all[i].hasResUrl) out.push_back(all[i].resUrl);
  }
  return true;
}

bool SonosClient::createSavedQueue(const String& title, const std::vector<MediaEntry>& tracks, String& id,
                                   SonosError* err) {
  if (tracks.empty()) {
    if (err != nullptr) err->message = "CreateSavedQueue: no tracks";
    return false;
  }
  SoapValues out;
  if (!_av("CreateSavedQueue",
           {SoapArg{"Title", title},
            SoapArg{"EnqueuedURI", tracks[0].hasResUrl ? tracks[0].resUrl : String()},
            SoapArg{"EnqueuedURIMetaData", tracks[0].toSonosDidl()}},
           out, err))
    return false;
  id = soapValue(out, "AssignedObjectID");
  String updateId = soapValue(out, "NewUpdateID");
  if (updateId.length() == 0) updateId = "0";
  for (size_t i = 1; i < tracks.size(); i++) {
    SoapValues added;
    if (!_av("AddURIToSavedQueue",
             {SoapArg{"ObjectID", id},
              SoapArg{"UpdateID", updateId},
              SoapArg{"EnqueuedURI", tracks[i].hasResUrl ? tracks[i].resUrl : String()},
              SoapArg{"EnqueuedURIMetaData", tracks[i].toSonosDidl()},
              SoapArg{"AddAtIndex", "4294967295"}},
             added, err))
      return false;
    String newUpdate = soapValue(added, "NewUpdateID");
    if (newUpdate.length() > 0) updateId = newUpdate;
  }
  return true;
}

bool SonosClient::destroySavedQueue(const String& id, SonosError* err) {
  SoapValues out;
  return soapCall(kContentDirPath, kContentDirService, "DestroyObject", {SoapArg{"ObjectID", id}}, out, err);
}

bool SonosClient::fullQueue(std::vector<MediaEntry>& out, SonosError* err) {
  out.clear();
  while ((int)out.size() < kMaxQueueLength) {
    QueuePage page;
    if (!queue(page, err, (int)out.size(), 200)) return false;
    for (size_t i = 0; i < page.entries.size(); i++) out.push_back(page.entries[i]);
    if (page.entries.empty() || (int)out.size() >= page.total) break;
  }
  return true;
}

bool SonosClient::removeFromQueue(int number, const String& updateId, SonosError* err) {
  String objectId = String("Q:0/") + String(number);
  return _avSimple("RemoveTrackFromQueue", {SoapArg{"ObjectID", objectId}, SoapArg{"UpdateID", updateId}}, err);
}

bool SonosClient::reorderQueue(int from, int insertBefore, const String& updateId, SonosError* err) {
  return _avSimple("ReorderTracksInQueue",
                   {SoapArg{"StartingIndex", String(from)}, SoapArg{"NumberOfTracks", "1"},
                    SoapArg{"InsertBefore", String(insertBefore)}, SoapArg{"UpdateID", updateId}},
                   err);
}

bool SonosClient::clearQueue(SonosError* err) {
  return _avSimple("RemoveAllTracksFromQueue", SoapArgs(), err);
}

bool SonosClient::groupVolume(int& volume, SonosError* err) {
  SoapValues out;
  if (!soapCall(kGroupRcPath, kGroupRcService, "GetGroupVolume", {SoapArg{"InstanceID", "0"}}, out, err))
    return false;
  int v = 0;
  if (!parseIntStrict(soapValue(out, "CurrentVolume"), v)) v = 0;
  volume = v;
  return true;
}

bool SonosClient::snapshotGroupVolume(SonosError* err) {
  SoapValues out;
  return soapCall(kGroupRcPath, kGroupRcService, "SnapshotGroupVolume", {SoapArg{"InstanceID", "0"}}, out, err);
}

bool SonosClient::setGroupVolume(int volume, SonosError* err) {
  if (!snapshotGroupVolume(err)) return false;
  SoapValues out;
  return soapCall(kGroupRcPath, kGroupRcService, "SetGroupVolume",
                  {SoapArg{"InstanceID", "0"}, SoapArg{"DesiredVolume", String(volume)}}, out, err);
}

bool SonosClient::groupMuted(bool& muted, SonosError* err) {
  SoapValues out;
  if (!soapCall(kGroupRcPath, kGroupRcService, "GetGroupMute", {SoapArg{"InstanceID", "0"}}, out, err))
    return false;
  muted = (soapValue(out, "CurrentMute") == "1");
  return true;
}

bool SonosClient::setGroupMuted(bool mute, SonosError* err) {
  SoapValues out;
  return soapCall(kGroupRcPath, kGroupRcService, "SetGroupMute",
                  {SoapArg{"InstanceID", "0"}, SoapArg{"DesiredMute", mute ? "1" : "0"}}, out, err);
}

bool SonosClient::volume(int& volume, SonosError* err) {
  SoapValues out;
  if (!_rc("GetVolume", {SoapArg{"Channel", "Master"}}, out, err)) return false;
  int v = 0;
  if (!parseIntStrict(soapValue(out, "CurrentVolume"), v)) v = 0;
  volume = v;
  return true;
}

bool SonosClient::setVolume(int volume, SonosError* err) {
  return _rcSimple("SetVolume",
                   {SoapArg{"Channel", "Master"}, SoapArg{"DesiredVolume", String(volume)}}, err);
}

bool SonosClient::channelVolume(const String& channel, int& volume, SonosError* err) {
  SoapValues out;
  if (!_rc("GetVolume", {SoapArg{"Channel", channel}}, out, err)) return false;
  int v = 100;
  if (!parseIntStrict(soapValue(out, "CurrentVolume"), v)) v = 100;
  volume = v;
  return true;
}

bool SonosClient::setChannelVolume(const String& channel, int volume, SonosError* err) {
  return _rcSimple("SetVolume",
                   {SoapArg{"Channel", channel}, SoapArg{"DesiredVolume", String(volume)}}, err);
}

bool SonosClient::sound(Sound& out, SonosError* err) {
  SoapValues bassOut, trebleOut, loudOut;
  if (!_rc("GetBass", SoapArgs(), bassOut, err)) return false;
  if (!_rc("GetTreble", SoapArgs(), trebleOut, err)) return false;
  if (!_rc("GetLoudness", {SoapArg{"Channel", "Master"}}, loudOut, err)) return false;
  int bass = 0, treble = 0;
  if (!parseIntStrict(soapValue(bassOut, "CurrentBass"), bass)) bass = 0;
  if (!parseIntStrict(soapValue(trebleOut, "CurrentTreble"), treble)) treble = 0;
  out.bass = bass;
  out.treble = treble;
  out.loudness = (soapValue(loudOut, "CurrentLoudness") == "1");
  return true;
}

bool SonosClient::setBass(int bass, SonosError* err) {
  return _rcSimple("SetBass", {SoapArg{"DesiredBass", String(bass)}}, err);
}

bool SonosClient::setTreble(int treble, SonosError* err) {
  return _rcSimple("SetTreble", {SoapArg{"DesiredTreble", String(treble)}}, err);
}

bool SonosClient::setLoudness(bool on, SonosError* err) {
  return _rcSimple("SetLoudness",
                   {SoapArg{"Channel", "Master"}, SoapArg{"DesiredLoudness", on ? "1" : "0"}}, err);
}

bool SonosClient::muted(bool& muted, SonosError* err) {
  SoapValues out;
  if (!_rc("GetMute", {SoapArg{"Channel", "Master"}}, out, err)) return false;
  muted = (soapValue(out, "CurrentMute") == "1");
  return true;
}

bool SonosClient::setMuted(bool mute, SonosError* err) {
  return _rcSimple("SetMute",
                   {SoapArg{"Channel", "Master"}, SoapArg{"DesiredMute", mute ? "1" : "0"}}, err);
}

bool SonosClient::join(const SonosRoom& coordinator, SonosError* err) {
  return setAvTransportUri(String("x-rincon:") + coordinator.uuid, "", err);
}

bool SonosClient::leave(SonosError* err) {
  return _avSimple("BecomeCoordinatorOfStandaloneGroup", SoapArgs(), err);
}

bool SonosClient::delegate(const SonosRoom& newCoordinator, SonosError* err) {
  return _avSimple("DelegateGroupCoordinationTo",
                   {SoapArg{"NewCoordinator", newCoordinator.uuid}, SoapArg{"RejoinGroup", "0"}}, err);
}

bool SonosClient::pauseMusic(bool& paused, SonosError* err) {
  paused = false;
  SoapValues media;
  if (!_av("GetMediaInfo", SoapArgs(), media, err)) return false;
  if (soapValue(media, "CurrentURI").startsWith("x-sonos-htastream")) return true;
  SoapValues transport;
  if (!_av("GetTransportInfo", SoapArgs(), transport, err)) return false;
  String state = soapValue(transport, "CurrentTransportState");
  if (state != "PLAYING" && state != "TRANSITIONING") return true;
  if (!pause(err)) return false;
  paused = true;
  return true;
}

/// Seconds since 1970 from "2026-12-23 14:05:00"; -1 when that fails.
static long long parseMoment(const String& text) {
  int y, mo, d, h, mi, s;
  if (sscanf(text.c_str(), "%d-%d-%d%*c%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return -1;
  if (mo <= 2) y--;
  long long era = y / 400, yoe = y % 400;
  long long doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  return days * 86400 + h * 3600 + mi * 60 + s;
}

bool SonosClient::timeOffset(int& seconds, SonosError* err) {
  SoapValues out;
  if (!soapCall(kAlarmPath, kAlarmService, "GetTimeNow", SoapArgs(), out, err)) return false;
  long long utc = parseMoment(soapValue(out, "CurrentUTCTime"));
  long long local = parseMoment(soapValue(out, "CurrentLocalTime"));
  if (utc < 0 || local < 0) return false;
  // Round to a quarter of an hour: the two times may be a second apart.
  long long quarters = (local - utc + (local >= utc ? 450 : -450)) / 900;
  seconds = (int)quarters * 900;
  return seconds >= -14 * 3600 && seconds <= 14 * 3600;
}

bool SonosClient::listAlarms(std::vector<SonosAlarm>& out, SonosError* err) {
  SoapValues values;
  if (!soapCall(kAlarmPath, kAlarmService, "ListAlarms", SoapArgs(), values, err)) return false;
  out = parseAlarms(soapValue(values, "CurrentAlarmList"));
  return true;
}

bool SonosClient::createAlarm(const SonosAlarm& alarm, String& id, SonosError* err) {
  SoapValues out;
  if (!soapCall(kAlarmPath, kAlarmService, "CreateAlarm", alarm.toArgs(), out, err)) return false;
  id = soapValue(out, "AssignedID");
  return true;
}

bool SonosClient::updateAlarm(const SonosAlarm& alarm, SonosError* err) {
  SoapArgs args;
  args.push_back(SoapArg{"ID", alarm.id});
  SoapArgs bodyArgs = alarm.toArgs();
  for (size_t i = 0; i < bodyArgs.size(); i++) args.push_back(bodyArgs[i]);
  SoapValues out;
  return soapCall(kAlarmPath, kAlarmService, "UpdateAlarm", args, out, err);
}

bool SonosClient::destroyAlarm(const String& id, SonosError* err) {
  SoapValues out;
  return soapCall(kAlarmPath, kAlarmService, "DestroyAlarm", {SoapArg{"ID", id}}, out, err);
}

}  // namespace sonos
