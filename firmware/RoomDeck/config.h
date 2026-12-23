// Settings you may want to change. Wifi, language and the music server are chosen
// on the screen itself, so there is nothing you have to fill in here.
#pragma once

#include <Arduino.h>

constexpr uint32_t kDimAfterMs = 30000;  // dim and show the clock after this time without touch
constexpr int kDimPercent = 15;          // brightness while dimmed
