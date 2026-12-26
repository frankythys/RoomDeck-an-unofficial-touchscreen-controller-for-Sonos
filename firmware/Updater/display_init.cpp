#include "display_init.h"

#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <lvgl_private.h>
#include <soc/gpio_reg.h>

#include <algorithm>

#include "touch_init.h"
#include "ui.h"

static Arduino_ESP32QSPI* g_bus = nullptr;
static Arduino_NV3041A* g_panel = nullptr;
static Arduino_GFX* g_gfx = nullptr;
static lv_display_t* g_display = nullptr;
static lv_indev_t* g_indev = nullptr;
static uint8_t* g_drawBuf = nullptr;
static uint8_t* g_frame = nullptr;  // copy in PSRAM of what is on the screen

// Backlight PWM.
static const int kPwmFreq = 5000;
static const int kPwmBits = 10;
#if ESP_ARDUINO_VERSION_MAJOR < 3
static const int kPwmChannel = 7;
#endif

// Two draw buffers of 20 lines: while one goes to the screen, LVGL already draws
// in the other. Small enough for internal RAM, where drawing is much faster than
// in PSRAM.
static const uint32_t kDrawBufLines = 20;
static const uint32_t kDrawBufBytes = (uint32_t)kDisplayWidth * kDrawBufLines * 2U;

// ---- Sending the picture in the background ----
// The library waits until every piece of the picture is sent. So after startup we
// talk to the screen ourselves, with the same commands, and DMA does the work.

static const int kSpiHz = 32000000;             // highest speed of the NV3041A
static const uint32_t kMaxSendBytes = 16384;    // the bus is set up for 16392 bytes
static const int kMaxSends = kDrawBufBytes / kMaxSendBytes + 1;
static const uint8_t kColumns = 0x2A, kRows = 0x2B, kWriteMemory = 0x2C;

static spi_device_handle_t g_spi = nullptr;
static spi_transaction_ext_t g_sends[kMaxSends];
static int g_sending = 0;  // pieces that are still on their way

static_assert(kQspiCs >= 32, "CS is in the second GPIO register");
static inline void IRAM_ATTR csLow() { REG_WRITE(GPIO_OUT1_W1TC_REG, 1UL << (kQspiCs - 32)); }
static inline void IRAM_ATTR csHigh() { REG_WRITE(GPIO_OUT1_W1TS_REG, 1UL << (kQspiCs - 32)); }

/// After the last piece the interrupt releases the screen.
static void IRAM_ATTR onSent(spi_transaction_t* t) {
  if (t->user != nullptr) csHigh();
}

static void waitSent() {
  while (g_sending > 0) {
    spi_transaction_t* done = nullptr;
    spi_device_get_trans_result(g_spi, &done, portMAX_DELAY);
    g_sending--;
  }
}

/// Command with two numbers (from and to), or without them when range is false.
static void sendCommand(uint8_t command, bool range, uint16_t from = 0, uint16_t to = 0) {
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR;
  t.cmd = 0x02;
  t.addr = (uint32_t)command << 8;
  if (range) {
    t.flags |= SPI_TRANS_USE_TXDATA;
    t.tx_data[0] = from >> 8;
    t.tx_data[1] = from & 0xFF;
    t.tx_data[2] = to >> 8;
    t.tx_data[3] = to & 0xFF;
    t.length = 32;
  }
  csLow();
  spi_device_polling_transmit(g_spi, &t);
  csHigh();
}

static bool initSending() {
  spi_device_interface_config_t device = {};
  device.command_bits = 8;
  device.address_bits = 24;
  device.mode = 0;
  device.clock_speed_hz = kSpiHz;
  device.spics_io_num = -1;  // we handle CS ourselves
  device.flags = SPI_DEVICE_HALFDUPLEX;
  device.queue_size = kMaxSends;
  device.post_cb = onSent;
  if (spi_bus_add_device(ESP32QSPI_SPI_HOST, &device, &g_spi) != ESP_OK) return false;
  // From here on the bus is ours alone.
  return spi_device_acquire_bus(g_spi, portMAX_DELAY) == ESP_OK;
}

/// Starts sending a piece of the picture; px_map has to stay until waitSent().
static void sendArea(const lv_area_t* area, const uint8_t* px_map) {
  waitSent();
  uint32_t pixels = lv_area_get_size(area);
  sendCommand(kColumns, true, area->x1, area->x2);
  sendCommand(kRows, true, area->y1, area->y2);
  sendCommand(kWriteMemory, false);
  uint32_t left = pixels * 2;
  csLow();
  for (int i = 0; left > 0 && i < kMaxSends; i++) {
    uint32_t bytes = left < kMaxSendBytes ? left : kMaxSendBytes;
    left -= bytes;
    spi_transaction_ext_t& send = g_sends[i];
    send = {};
    send.base.flags = SPI_TRANS_MODE_QIO;
    if (i == 0) {
      send.base.cmd = 0x32;
      send.base.addr = 0x003C00;
    } else {
      // Continuation of the same piece: only pixels, no command before it.
      send.base.flags |= SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY;
    }
    send.base.tx_buffer = px_map;
    send.base.length = bytes * 8;
    send.base.user = left == 0 ? &send : nullptr;
    px_map += bytes;
    if (spi_device_queue_trans(g_spi, &send.base, portMAX_DELAY) != ESP_OK) {
      waitSent();
      csHigh();
      return;
    }
    g_sending++;
  }
}

static uint8_t* framePixel(int x, int y) { return g_frame + (y * kDisplayWidth + x) * 2; }

static void flushCb(lv_display_t*, const lv_area_t* area, uint8_t* px_map) {
  waitSent();
  lv_draw_rgb565_swap(px_map, lv_area_get_size(area));  // the screen wants the high byte first
  sendArea(area, px_map);
  if (g_frame == nullptr) return;
  size_t row = lv_area_get_width(area) * 2;
  for (int y = area->y1; y <= area->y2; y++, px_map += row) memcpy(framePixel(area->x1, y), px_map, row);
}

// ---- Scrolling: shifting the picture ----
// Redrawing a whole list takes longer than sending it. So while scrolling we shift
// the copy and LVGL only draws the strip that is new.

static const int kBarWidth = 6;   // column on the right with the scroll bar
static lv_area_t g_shiftArea;     // list that shifts
static int g_shiftUp = 0;         // this many lines up since the previous picture
static bool g_shifting = false;   // g_shiftArea and g_shiftUp are valid
static lv_area_t g_nextArea;      // list that LVGL is about to redraw completely
static int g_nextUp = 0;          // 0 = none

static bool sameArea(const lv_area_t& a, const lv_area_t& b) {
  return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}

void displayShift(const lv_area_t& area, int up) {
  g_nextUp = 0;
  if (g_frame == nullptr || up == 0 || abs(up) >= lv_area_get_height(&area)) return;
  if ((area.x1 & 1) != 0 || (area.x2 & 1) == 0) return;  // see onInvalidate
  if (area.x1 < 0 || area.y1 < 0 || area.x2 >= kDisplayWidth || area.y2 >= kDisplayHeight) return;
  if (g_shifting && !sameArea(area, g_shiftArea)) return;  // a second list in the same picture
  // What is already waiting to be redrawn shifts along.
  lv_area_t moved[LV_INV_BUF_SIZE];
  int count = 0;
  for (uint32_t i = 0; i < g_display->inv_p; i++) {
    lv_area_t a;
    if (!lv_area_intersect(&a, &g_display->inv_areas[i], &area)) continue;
    lv_area_move(&a, 0, -up);
    if (lv_area_intersect(&a, &a, &area)) moved[count++] = a;
  }
  for (int i = 0; i < count; i++) lv_inv_area(g_display, &moved[i]);
  lv_area_t bar = area;  // the scroll bar moves differently from the list
  bar.x1 = bar.x2 - kBarWidth + 1;
  lv_inv_area(g_display, &bar);
  g_nextArea = area;
  g_nextUp = up;
}

/// Shifts the picture and sends it right away; the new strip follows from LVGL.
static void onRenderStart(lv_event_t*) {
  bool shifting = g_shifting;
  int up = g_shiftUp;
  g_shifting = false;
  g_shiftUp = g_nextUp = 0;
  const lv_area_t& all = g_shiftArea;
  int lines = shifting ? lv_area_get_height(&all) - abs(up) : 0;
  if (up == 0 || lines <= 0) return;
  for (uint32_t i = 0; i < g_display->inv_p; i++) {
    // When the whole list is redrawn anyway, shifting is wasted effort.
    if (!g_display->inv_area_joined[i] && lv_area_is_in(&all, &g_display->inv_areas[i], 0)) return;
  }
  waitSent();
  const size_t row = lv_area_get_width(&all) * 2;
  const int most = kDrawBufBytes / row;
  uint8_t* buffer = g_drawBuf;
  for (int done = 0; done < lines;) {
    int n = std::min(most, lines - done);
    // Up goes from top to bottom and down the other way: nothing still needed gets overwritten.
    lv_area_t to = all;
    to.y1 = up > 0 ? all.y1 + done : all.y2 - done - n + 1;
    to.y2 = to.y1 + n - 1;
    for (int i = 0; i < n; i++) memcpy(buffer + i * row, framePixel(all.x1, to.y1 + i + up), row);
    sendArea(&to, buffer);
    for (int i = 0; i < n; i++) memcpy(framePixel(all.x1, to.y1 + i), buffer + i * row, row);
    buffer = buffer == g_drawBuf ? g_drawBuf + kDrawBufBytes : g_drawBuf;
    done += n;
  }
  waitSent();  // LVGL is about to draw in one of these two buffers
}

/// Only pieces with an even width: DMA wants multiples of four bytes and would
/// have to copy an odd piece first.
static void onInvalidate(lv_event_t* e) {
  lv_area_t* area = (lv_area_t*)lv_event_get_param(e);
  if (g_nextUp != 0 && sameArea(*area, g_nextArea)) {
    // The whole list after a scroll step: only the strip that appears.
    if (g_nextUp > 0) area->y1 = area->y2 - g_nextUp + 1;
    else area->y2 = area->y1 - g_nextUp - 1;
    g_shiftArea = g_nextArea;
    g_shiftUp += g_nextUp;
    g_shifting = true;
    g_nextUp = 0;
  }
  area->x1 &= ~1;
  area->x2 |= 1;
}

/// LVGL calls this when it waits for a free draw buffer.
static void flushWaitCb(lv_display_t*) { waitSent(); }

static void touchReadCb(lv_indev_t* indev, lv_indev_data_t* data) {
  uint16_t x = 0;
  uint16_t y = 0;
  bool pressed = touchRead(x, y, lv_indev_get_scroll_obj(indev) != nullptr);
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

  // Shared bus: after startup initSending() takes it over.
  g_bus = new Arduino_ESP32QSPI(kQspiCs, kQspiSck, kQspiD0, kQspiD1, kQspiD2, kQspiD3, true);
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

  // Everything works without this copy too, but scrolling is less smooth.
  g_frame = (uint8_t*)heap_caps_aligned_alloc(32, kDisplayWidth * kDisplayHeight * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  g_display = lv_display_create(kDisplayWidth, kDisplayHeight);
  if (g_display == nullptr) return false;
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);

  // Draw buffers in internal RAM; together as large as a single one of 40 lines.
  g_drawBuf = (uint8_t*)heap_caps_aligned_alloc(16, 2 * kDrawBufBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (g_drawBuf == nullptr || !initSending()) return false;

  lv_display_set_buffers(g_display, g_drawBuf, g_drawBuf + kDrawBufBytes, kDrawBufBytes,
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_display, flushCb);
  lv_display_set_flush_wait_cb(g_display, flushWaitCb);
  lv_display_add_event_cb(g_display, onInvalidate, LV_EVENT_INVALIDATE_AREA, nullptr);
  lv_display_add_event_cb(g_display, onRenderStart, LV_EVENT_RENDER_START, nullptr);

  g_indev = lv_indev_create();
  if (g_indev == nullptr) return false;
  lv_indev_set_type(g_indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_indev, touchReadCb);
  lv_timer_t* touchTimer = lv_indev_get_read_timer(g_indev);
  if (touchTimer != nullptr) lv_timer_set_period(touchTimer, 10);

  return true;
}
