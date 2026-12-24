#include "touch_init.h"

#include <TAMC_GT911.h>
#include <Wire.h>

#include "display_init.h"

static TAMC_GT911 g_touch(kTouchSda, kTouchScl, kTouchInt, kTouchRst, kDisplayWidth, kDisplayHeight);
static bool g_touchReady = false;

// Status register of the GT911; the first touch point follows right after it.
static const uint16_t kRegStatus = 0x814E;
// Safety net: this long without a new reading means the finger is gone.
static const uint32_t kTouchTimeoutMs = 200;
// With a light tap the contact sometimes drops for a moment. Only after this
// time without contact is the finger really gone; otherwise one tap counts as two.
static const uint32_t kReleaseMs = 60;
// While scrolling the list would stand still this long before it glides on.
static const uint32_t kScrollReleaseMs = 20;
static bool g_contact = false;
static uint32_t g_lastTouchMs = 0;
static bool g_down = false;
static uint16_t g_lastX = 0;
static uint16_t g_lastY = 0;

/// Reads status and first point in one go and updates g_contact.
/// TAMC_GT911::read() also clears the status when nothing new is ready, which
/// throws away readings; that made dragging stutter.
static void readSample() {
  Wire.beginTransmission(GT911_ADDR1);
  Wire.write((uint8_t)(kRegStatus >> 8));
  Wire.write((uint8_t)(kRegStatus & 0xFF));
  if (Wire.endTransmission(false) != 0) return;
  uint8_t d[8];
  if (Wire.requestFrom((uint8_t)GT911_ADDR1, (uint8_t)sizeof(d)) != sizeof(d)) return;
  for (size_t i = 0; i < sizeof(d); i++) d[i] = (uint8_t)Wire.read();
  if ((d[0] & 0x80) == 0) return;  // no new reading yet: clear nothing

  uint8_t touches = d[0] & 0x0F;
  if (touches > 0) {
    uint16_t x = (uint16_t)(d[2] | (d[3] << 8));
    uint16_t y = (uint16_t)(d[4] | (d[5] << 8));
    g_lastX = (x >= kDisplayWidth) ? kDisplayWidth - 1 : x;
    g_lastY = (y >= kDisplayHeight) ? kDisplayHeight - 1 : y;
    g_lastTouchMs = millis();
  }
  g_contact = touches > 0;

  Wire.beginTransmission(GT911_ADDR1);
  Wire.write((uint8_t)(kRegStatus >> 8));
  Wire.write((uint8_t)(kRegStatus & 0xFF));
  Wire.write((uint8_t)0);
  Wire.endTransmission();
}

bool initTouch() {
  // Reset sequence: RST low, wait 200 ms, RST high, wait 200 ms.
  pinMode(kTouchInt, INPUT);
  pinMode(kTouchRst, OUTPUT);
  digitalWrite(kTouchRst, LOW);
  delay(200);
  digitalWrite(kTouchRst, HIGH);
  delay(200);

  // Start I2C and initialise the GT911 at address 0x5D.
  Wire.begin(kTouchSda, kTouchScl);
  g_touch.begin(GT911_ADDR1);  // 0x5D
  Wire.setClock(400000);       // The GT911 can do 400 kHz; shortens the reading time per touch.
  g_touch.setResolution(kDisplayWidth, kDisplayHeight);
  // TAMC_GT911 calls the unmirrored coordinates ROTATION_INVERTED.
  g_touch.setRotation(ROTATION_INVERTED);

  // Does a GT911 answer at all? If not, this may be the R version (XPT2046).
  Wire.beginTransmission(GT911_ADDR1);
  g_touchReady = (Wire.endTransmission() == 0);
  return g_touchReady;
}

bool touchRead(uint16_t& x, uint16_t& y, bool scrolling) {
  if (!g_touchReady) return false;
  readSample();
  uint32_t since = millis() - g_lastTouchMs;
  if (g_contact) {
    if (since > kTouchTimeoutMs) g_contact = false;
    g_down = g_contact;
  } else if (since > (scrolling ? kScrollReleaseMs : kReleaseMs)) {
    g_down = false;
  }
  x = g_lastX;
  y = g_lastY;
  return g_down;
}
