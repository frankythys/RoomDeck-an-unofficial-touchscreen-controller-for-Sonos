// Display and LVGL 9.6.1 for the Guition JC4827W543C (480x272, NV3041A over QSPI).
#pragma once

#include <Arduino.h>
#include <lvgl.h>
#include "Arduino_GFX_Library.h"

// Screen size.
constexpr int kDisplayWidth = 480;
constexpr int kDisplayHeight = 272;

// QSPI pins of the JC4827W543C.
constexpr int kQspiCs = 45;
constexpr int kQspiSck = 47;
constexpr int kQspiD0 = 21;
constexpr int kQspiD1 = 48;
constexpr int kQspiD2 = 40;
constexpr int kQspiD3 = 39;

// Backlight of the Guition JC4827W543C: GPIO 1.
constexpr int kBacklightPin = 1;

/// Starts backlight, QSPI bus and the NV3041A (rotation 0, IPS).
bool initDisplay();

/// Starts LVGL 9, creates the display and the touch input device (GT911).
bool initLvgl();

/// Brightness of the backlight in percent (0-100).
void setBacklight(int percent);

/// Returns the active Arduino_GFX instance.
Arduino_GFX* displayGfx();

/// Reports right after a scroll step that the contents of area went up this many
/// lines (negative = down). Nothing else may cover that area.
void displayShift(const lv_area_t& area, int up);
