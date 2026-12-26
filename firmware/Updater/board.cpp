#include "board.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <psa/crypto.h>

#include <algorithm>

#include "receiver.h"

namespace board {

static std::string g_reason;
static String g_ssid, g_password;
static bool g_dutch = false;
static esp_ota_handle_t g_writing = 0;

static const esp_partition_t* roomDeck() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
}

void begin() {
  Preferences prefs;
  if (prefs.begin("scherm", true)) {
    g_dutch = prefs.getInt("taal", 0) == 1;
    prefs.end();
  }
  bool asked = false;
  if (prefs.begin("update", false)) {
    asked = prefs.getBool("asked", false);
    g_reason = prefs.getString("reason", "").c_str();
    if (asked) prefs.remove("asked");
    if (!g_reason.empty()) prefs.remove("reason");
    prefs.end();
  }
  if (asked) {
    // As long as nothing is written, switching the power off and on brings RoomDeck back.
    esp_ota_set_boot_partition(roomDeck());
  } else {
    std::string what = say("RoomDeck did not start properly", "RoomDeck startte niet goed op");
    g_reason = g_reason.empty() ? what : what + " (" + g_reason + ")";
  }
}

const std::string& reason() { return g_reason; }
const char* say(const char* english, const char* dutch) { return g_dutch ? dutch : english; }

bool wifiStart() {
  Preferences prefs;
  if (prefs.begin("wifi", true)) {
    g_ssid = prefs.getString("naam", "");
    g_password = prefs.getString("sleutel", "");
    prefs.end();
  }
  WiFi.mode(WIFI_STA);
  wifi_config_t kept = {};
  if (g_ssid.length() == 0 && esp_wifi_get_config(WIFI_IF_STA, &kept) == ESP_OK) {
    // Just like RoomDeck: the wifi part of the board keeps the last network itself too.
    char name[33] = {}, password[65] = {};
    memcpy(name, kept.sta.ssid, 32);
    memcpy(password, kept.sta.password, 64);
    g_ssid = name;
    g_password = password;
  }
  if (g_ssid.length() == 0) return false;
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(g_ssid.c_str(), g_password.c_str());
  return true;
}

bool wifiConnected() {
  static bool mdns = false;
  if (WiFi.status() != WL_CONNECTED) return false;
  if (!mdns) mdns = MDNS.begin(receiver::kName);
  return true;
}

void wifiRetry() {
  WiFi.disconnect();
  delay(100);
  WiFi.begin(g_ssid.c_str(), g_password.c_str());
}

std::string wifiName() { return g_ssid.c_str(); }
std::string wifiAddress() { return WiFi.localIP().toString().c_str(); }

uint32_t randomNumber() { return esp_random(); }
void wait(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }
uint8_t* allocate(size_t bytes) { return (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void release(uint8_t* block) { heap_caps_free(block); }

bool sha256(const uint8_t* data, size_t n, uint8_t out[32]) {
  psa_crypto_init();
  psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
  if (psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS) return false;
  for (size_t at = 0; at < n; at += 65536) {
    if (psa_hash_update(&op, data + at, std::min<size_t>(65536, n - at)) != PSA_SUCCESS) {
      psa_hash_abort(&op);
      return false;
    }
    wait(1);
  }
  size_t done = 0;
  return psa_hash_finish(&op, out, 32, &done) == PSA_SUCCESS && done == 32;
}

size_t capacity() {
  const esp_partition_t* part = roomDeck();
  return part == nullptr ? 0 : part->size;
}

bool writeBegin() {
  // First make this program the one that starts, only then erase anything.
  if (esp_ota_set_boot_partition(esp_ota_get_running_partition()) != ESP_OK) return false;
  return esp_ota_begin(roomDeck(), OTA_WITH_SEQUENTIAL_WRITES, &g_writing) == ESP_OK;
}

bool write(const uint8_t* data, size_t n) {
  static uint8_t block[4096];  // the flash memory does not read from PSRAM directly
  while (n > 0) {
    size_t part = std::min(n, sizeof(block));
    memcpy(block, data, part);
    if (esp_ota_write(g_writing, block, part) != ESP_OK) {
      esp_ota_abort(g_writing);
      return false;
    }
    data += part;
    n -= part;
    wait(1);
  }
  return true;
}

bool writeEnd() { return esp_ota_end(g_writing) == ESP_OK && esp_ota_set_boot_partition(roomDeck()) == ESP_OK; }

bool startRoomDeck() {
  if (esp_ota_set_boot_partition(roomDeck()) != ESP_OK) return false;
  delay(100);
  ESP.restart();
  return true;
}

}  // namespace board
