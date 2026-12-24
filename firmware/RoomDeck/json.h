// Reads JSON. Texts are converted in place and get a zero at the end;
// nothing is copied. Used for the music server and for the lights.
#pragma once

#include <stdint.h>
#include <stdlib.h>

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
