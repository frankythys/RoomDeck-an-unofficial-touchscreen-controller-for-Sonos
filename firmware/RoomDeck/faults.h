// Remembers on the board itself what went wrong: restarts and lost wifi.
// Shown at the bottom of Settings. Never holds passwords, keys or names.
#pragma once

#include <Arduino.h>
#include <atomic>

namespace faults {

extern std::atomic<uint32_t> version;

/// At startup: reads why the board restarted.
void begin();
/// Saves a line, together with the free internal memory.
void note(const String& what);
/// The last lines, newest first.
String text();

}  // namespace faults
