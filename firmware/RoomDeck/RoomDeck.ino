// RoomDeck: a touchscreen controller for Sonos, Shelly, Smart Life and Sonoff iHost on the
// Guition JC4827W543C (ESP32-S3).
// Made by Franky Thys, https://shapecode.be
// Display: NV3041A over QSPI. Touch: GT911. LVGL 9.6.1. Sonos over UPnP/SOAP on port 1400.
//
// Who does what:
//   core 1  loop()      screen and touch, never waits for the network
//   core 0  "sonos"     all commands to and readings from the speakers
//   core 0  "covers"    downloads and shrinks album covers
//   core 0  "lights"    finds, switches and follows Shellys and the iHost
//   core 0  "smartlife" the same for Smart Life devices
//
// Wifi, language and music server are chosen on the screen; nothing to fill in here.

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <lvgl.h>

#include "display_init.h"
#include "lang.h"
#include "faults.h"
#include "sonos_app.h"
#include "touch_init.h"
#include "ui.h"
#include "update.h"

// LVGL needs more stack while drawing than the default 8 kB.
SET_LOOP_TASK_STACK_SIZE(20 * 1024);

// Survives a restart: the step at which the previous startup went wrong.
RTC_NOINIT_ATTR static uint32_t g_bootMagic;
RTC_NOINIT_ATTR static uint32_t g_bootStep;
RTC_NOINIT_ATTR static uint32_t g_bootCrashes;
static const uint32_t kBootMagic = 0x50A05001;
static bool g_bootDone = false;

static const char* stepName(uint32_t step) {
  static const char* names[] = {"start", "touch", "LVGL", "screens", "wifi and Sonos", "after startup"};
  return step < 6 ? names[step] : "unknown";
}

static void bootStep(uint32_t step) {
  g_bootStep = step;
  Serial.printf("Step %u: %s (internal free %u, PSRAM free %u)\n", (unsigned)step, stepName(step),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
}

/// Shows a problem on the screen and stops, instead of restarting forever.
static void showProblem(const char* title, const char* line1, const char* line2) {
  setBacklight(100);
  Arduino_GFX* gfx = displayGfx();
  gfx->fillScreen(0x0000);
  gfx->setTextColor(0xFBA2);
  gfx->setTextSize(3);
  gfx->setCursor(16, 30);
  gfx->println(title);
  gfx->setTextColor(0xFFFF);
  gfx->setTextSize(2);
  gfx->setCursor(16, 90);
  gfx->println(line1);
  gfx->setCursor(16, 130);
  gfx->println(line2);
  while (true) {
    Serial.printf("%s | %s | %s\n", title, line1, line2);
    delay(2000);
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  // Small blocks in PSRAM too: that keeps the internal memory free for the wifi.
  if (psramFound()) heap_caps_malloc_extmem_enable(256);

  esp_reset_reason_t reason = esp_reset_reason();
  bool crashed = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
                 reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
  if (g_bootMagic != kBootMagic || !crashed) {
    g_bootMagic = kBootMagic;
    g_bootCrashes = 0;
    g_bootStep = 0;
  } else {
    g_bootCrashes++;
  }

  if (!initDisplay()) {
    setBacklight(100);
    Serial.println("ERROR: the display does not start; check the board settings.");
    while (true) delay(1000);
  }
  setBacklight(75);

  if (g_bootCrashes >= 3) {
    char where[48];
    char why[48];
    snprintf(where, sizeof(where), "Step %u: %s", (unsigned)g_bootStep, stepName(g_bootStep));
    snprintf(why, sizeof(why), "Reason %d, PSRAM %u kB", (int)reason, (unsigned)(ESP.getPsramSize() / 1024));
    g_bootCrashes = 0;
    update::start(where);  // so another version can be sent over wifi
    showProblem("Startup failed", where, why);
  }
  if (!psramFound()) {
    showProblem("No PSRAM", "Set in Arduino:", "Tools > PSRAM > OPI PSRAM");
  }

  bootStep(1);
  bool touchOk = initTouch();
  bootStep(2);
  if (!initLvgl()) {
    showProblem("LVGL failed", "Not enough memory", "See Serial Monitor");
  }
  bootStep(3);
  uiInit();
  if (!touchOk) {
    Serial.println("ERROR: no GT911 touch controller found (is this the R version with XPT2046?).");
    uiToast(tr("No GT911 touch controller found"));
  }
  bootStep(4);
  faults::begin();
  app::begin();
  bootStep(5);
}

void loop() {
  uint32_t wait = lv_timer_handler();
  delay(wait > 5 ? 5 : (wait == 0 ? 1 : wait));
  static bool confirmed = false;
  if (!confirmed && millis() > 15000) {
    confirmed = true;
    update::confirm();
  }
  // A minute without a crash counts as a good start.
  if (!g_bootDone && millis() > 60000) {
    g_bootDone = true;
    g_bootCrashes = 0;
  }
}
