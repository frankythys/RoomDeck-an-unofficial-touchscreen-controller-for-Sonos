// LVGL 9.6.1 user interface (480x272).
#pragma once

#include <Arduino.h>

/// Builds all screens and turns the backlight on.
void uiInit();

/// Briefly shows a message at the bottom of the screen.
void uiToast(const String& text, bool good = false);

/// Filters the touch: wakes a sleeping screen without operating anything.
/// Returns true when LVGL may see the touch.
bool uiFilterTouch(bool pressed);
