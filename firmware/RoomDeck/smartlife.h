// Smart Life devices (Tuya) for the Lights screen: plugs, shutters and lights.
// Signing in once with a QR code on the screen fetches the list and the keys;
// after that everything goes straight over your own wifi. A task of its own on core 0 does
// the network traffic, so a slow device does not hold up the Shellys and the iHost.
#pragma once

#include <Arduino.h>

namespace smartlife {

enum class Stage : uint8_t {
  Idle,
  Asking,   // asks for a QR code
  Scan,     // waits until the QR code is scanned
  Fetching  // fetches the devices
};

struct State {
  Stage stage = Stage::Idle;
  String qr;  // text for the QR code, while in Scan
  int done = 0, total = 0;  // while in Fetching
  String error;    // why the previous attempt failed
  // For finding a problem: known devices, found on the wifi, answering.
  int units = 0, located = 0, answering = 0;
  int heard = 0, understood = 0;  // announcements by devices
  String trouble;                 // first device that does not answer, and why
  int viaHub = 0;  // devices behind a Smart Life hub: do not work here
};

/// Changes also raise lights::version.
State state();

/// Reads the saved devices and starts the background task.
void begin();
void setOpen(bool open);
void wake();

// ---- Commands (return right away) ----
/// Starts signing in with the user code from the Smart Life app.
void pair(const String& userCode);
void cancel();

}  // namespace smartlife
