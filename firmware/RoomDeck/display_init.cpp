#include "display_init.h"

#include <esp_heap_caps.h>
#include <lvgl.h>

#include "touch_init.h"
#include "ui.h"

static Arduino_ESP32QSPI* g_bus = nullptr;
static Arduino_NV3041A* g_panel = nullptr;
static Arduino_GFX* g_gfx = nullptr;
static lv_display_t* g_display = nullptr;
static lv_indev_t* g_indev = nullptr;
static void* g_drawBuf = nullptr;

// Backlight PWM.
static const int kPwmFreq = 5000;
static const int kPwmBits = 10;
#if ESP_ARDUINO_VERSION_MAJOR < 3
static const int kPwmChannel = 7;
#endif

// Draw buffer of 40 lines. Small enough for internal RAM, where drawing is much
// faster than in PSRAM.
static const uint32_t kDrawBufLines = 40;
static const uint32_t kDrawBufBytes = (uint32_t)kDisplayWidth * kDrawBufLines * 2U;

static void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  if (g_gfx != nullptr) {
    uint32_t w = (uint32_t)lv_area_get_width(area);
    uint32_t h = (uint32_t)lv_area_get_height(area);
    g_gfx->draw16bitRGBBitmap(area->x1, area->y1, reinterpret_cast<uint16_t*>(px_map), (int16_t)w,
                              (int16_t)h);
  }
  lv_display_flush_ready(disp);
}

static void touchReadCb(lv_indev_t* indev, lv_indev_data_t* data) {
  (void)indev;
  uint16_t x = 0;
  uint16_t y = 0;
  bool pressed = touchRead(x, y);
  // While the screensaver is on, a tap only wakes the screen.
  if (uiFilterTouch(pressed)) {
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

static uint32_t tickCb() { return millis(); }

Arduino_GFX* displayGfx() { return g_gfx; }

void setBacklight(int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  uint32_t duty = (uint32_t)percent * ((1U << kPwmBits) - 1U) / 100U;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(kBacklightPin, duty);
#else
  ledcWrite(kPwmChannel, duty);
#endif
}

bool initDisplay() {
  // Backlight over PWM (GPIO 1, active high); stays off until the picture is ready.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(kBacklightPin, kPwmFreq, kPwmBits);
#else
  ledcSetup(kPwmChannel, kPwmFreq, kPwmBits);
  ledcAttachPin(kBacklightPin, kPwmChannel);
#endif
  setBacklight(0);

  g_bus = new Arduino_ESP32QSPI(kQspiCs, kQspiSck, kQspiD0, kQspiD1, kQspiD2, kQspiD3);
  g_panel = new Arduino_NV3041A(g_bus, GFX_NOT_DEFINED /* RST */, 0 /* landscape rotation */, true /* IPS */);
  g_gfx = g_panel;
  if (!g_gfx->begin()) {
    return false;
  }
  g_gfx->fillScreen(0x0000);
  return true;
}

bool initLvgl() {
  if (g_gfx == nullptr) return false;

  lv_init();
  lv_tick_set_cb(tickCb);

  // Extra LVGL memory in PSRAM for lists with many rows.
  // A block may not be larger than LV_MEM_SIZE.
  for (int i = 0; i < 4; i++) {
    const size_t poolBytes = LV_MEM_SIZE - 1024U;
    void* pool = heap_caps_malloc(poolBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pool == nullptr) break;
    lv_mem_add_pool(pool, poolBytes);
  }

  g_display = lv_display_create(kDisplayWidth, kDisplayHeight);
  if (g_display == nullptr) return false;
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);

  // Draw buffer in internal RAM; PSRAM only when there is no other way.
  g_drawBuf = heap_caps_aligned_alloc(16, kDrawBufBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (g_drawBuf == nullptr) {
    g_drawBuf = heap_caps_aligned_alloc(16, kDrawBufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  if (g_drawBuf == nullptr) return false;

  lv_display_set_buffers(g_display, g_drawBuf, nullptr, kDrawBufBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_display, flushCb);

  g_indev = lv_indev_create();
  if (g_indev == nullptr) return false;
  lv_indev_set_type(g_indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_indev, touchReadCb);
  lv_timer_t* touchTimer = lv_indev_get_read_timer(g_indev);
  if (touchTimer != nullptr) lv_timer_set_period(touchTimer, 10);

  return true;
}
