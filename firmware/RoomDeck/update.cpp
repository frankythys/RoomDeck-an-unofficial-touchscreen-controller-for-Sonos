#include "update.h"

#include <Preferences.h>
#include <esp_ota_ops.h>

/// Otherwise Arduino approves a new version before it has done anything.
extern "C" bool verifyRollbackLater() { return true; }

namespace update {

static const esp_partition_t* updater() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
}

bool available() {
  const esp_partition_t* p = updater();
  esp_app_desc_t info;
  return p != nullptr && p != esp_ota_get_running_partition() && esp_ota_get_partition_description(p, &info) == ESP_OK;
}

void start(const String& reason) {
  if (!available()) return;
  Preferences prefs;
  if (prefs.begin("update", false)) {
    if (reason.length() > 0) prefs.putString("reason", reason);
    else prefs.putBool("asked", true);
    prefs.end();
  }
  if (esp_ota_set_boot_partition(updater()) != ESP_OK) return;
  delay(100);
  ESP.restart();
}

void confirm() {
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY)
    esp_ota_mark_app_valid_cancel_rollback();
}

}  // namespace update
