// Touch (GT911, I2C) for the Guition JC4827W543C.
#pragma once

#include <Arduino.h>

// I2C pins and GT911 lines.
constexpr int kTouchSda = 8;
constexpr int kTouchScl = 4;
constexpr int kTouchInt = 3;
constexpr int kTouchRst = 38;

/// Starts the GT911 (address 0x5D). Returns true when the touch controller is ready.
bool initTouch();

/// Reads the first touch point. Returns true when the screen is touched.
/// scrolling: the finger moves a list; then releasing counts sooner.
bool touchRead(uint16_t& x, uint16_t& y, bool scrolling);
