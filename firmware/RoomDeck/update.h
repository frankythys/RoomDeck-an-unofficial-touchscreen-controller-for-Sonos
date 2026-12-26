// Switching to the separate updater (new firmware over wifi).
#pragma once

#include <Arduino.h>

namespace update {

/// Is the updater on the board? Not after a normal upload from the Arduino IDE.
bool available();

/// Restarts the board in the updater. reason: why RoomDeck itself gives up; empty
/// if the user asked for it. Only returns if it does not work.
void start(const String& reason = "");

/// Reports that this version started well. Until then a crash brings the board to
/// the updater by itself.
void confirm();

}  // namespace update
