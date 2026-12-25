#include "faults.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <time.h>
#include <mutex>
#if __has_include(<esp_core_dump.h>)
#include <esp_core_dump.h>
#endif

namespace faults {

static const int kKeep = 5;  // so many lines are kept

std::atomic<uint32_t> version{1};
static std::mutex g_mutex;
static String g_lines;  // The last lines, newest first.

static String when() {
  time_t now = time(nullptr);
  if (now < 1700000000) return String((unsigned long)(millis() / 60000)) + " min up";
  struct tm t;
  localtime_r(&now, &t);
  char out[20];
  strftime(out, sizeof(out), "%d/%m %H:%M", &t);
  return out;
}

static void add(const String& line) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_lines = line + "\n" + g_lines;
  int at = -1;
  for (int i = 0; i < kKeep && (i == 0 || at >= 0); i++) at = g_lines.indexOf('\n', at + 1);
  if (at >= 0) g_lines = g_lines.substring(0, at + 1);
  Preferences prefs;
  if (prefs.begin("faults", false)) {
    prefs.putString("regels", g_lines);
    prefs.end();
  }
  Serial.println(line);
  version++;
}

void note(const String& what) {
  const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  auto kb = [](size_t bytes) { return String((unsigned)(bytes / 1024)); };
  add(when() + " " + what + " (free " + kb(heap_caps_get_free_size(internal)) + ", lowest " +
      kb(heap_caps_get_minimum_free_size(internal)) + ", block " + kb(heap_caps_get_largest_free_block(internal)) + " kB)");
}

/// A crash leaves its place in memory behind; we read that once.
static void readCrash() {
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
  if (esp_core_dump_image_check() != ESP_OK) return;
  // If reading it goes wrong as well, we throw it away the next time.
  Preferences prefs;
  bool again = prefs.begin("faults", false) && prefs.getBool("bezig", false);
  prefs.putBool("bezig", true);
  prefs.end();
  static esp_core_dump_summary_t s;
  if (!again && esp_core_dump_get_summary(&s) == ESP_OK) {
    s.exc_task[sizeof(s.exc_task) - 1] = 0;
    String line = String("Crash in ") + s.exc_task + " " + String((unsigned long)s.exc_pc, HEX);
    for (uint32_t i = 0; i < s.exc_bt_info.depth && i < 6; i++) line += " " + String((unsigned long)s.exc_bt_info.bt[i], HEX);
    char app[9] = {};
    memcpy(app, s.app_elf_sha256, 8);
    add(line + " [" + app + "]");
  }
  esp_core_dump_image_erase();
  if (prefs.begin("faults", false)) prefs.putBool("bezig", false);
  prefs.end();
#endif
}

void begin() {
  {
    Preferences prefs;
    if (prefs.begin("faults", false)) {
      g_lines = prefs.getString("regels", "");
      prefs.end();
    }
  }
  const char* why = nullptr;
  switch (esp_reset_reason()) {
    case ESP_RST_PANIC: why = "crash"; break;
    case ESP_RST_INT_WDT: why = "hang"; break;
    case ESP_RST_TASK_WDT: why = "hang"; break;
    case ESP_RST_WDT: why = "hang"; break;
    case ESP_RST_BROWNOUT: why = "not enough power"; break;
    default: break;
  }
  if (why != nullptr) add(String("Restart: ") + why);
  readCrash();
}

String text() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_lines;
}

}  // namespace faults
