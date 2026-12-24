// Fetches the list of Smart Life devices and their keys once, by signing in with
// the user code and QR code that Home Assistant also uses. After that everything is local.
// Nothing of the sign-in is stored.
//
// Everything here waits for the network: never call it from the screen.
#pragma once

#include <Arduino.h>
#include <functional>
#include <vector>

namespace tuya {

/// A control of a device: a plug, a shutter or a light.
struct Part {
  enum class Kind : char { Switch = 's', Cover = 'c', Light = 'l' } kind = Kind::Switch;
  int dp = 0;          // on/off, or up/stop/down
  String words[3];     // Cover: the words for up, stop and down
  int mode = 0;        // Light: white or color; 0 = not possible
  int bright = 0;      // Light: brightness of white; 0 = not possible
  int brightMin = 10;
  int brightMax = 1000;
  int colour = 0;      // Light: color; 0 = not possible
  bool shortColour = true;  // color as hhhhssssvvvv, otherwise rrggbbhhhhssvv
};

struct Found {
  String id;
  String key;  // never show or log
  String name;
  std::vector<Part> parts;
};

/// A sign-in, from QR code to devices. Never log the code and the keys.
class Login {
 public:
  enum class Answer : uint8_t { Ok, Refused, None };

  /// What went wrong with the last failed answer; contains no code or keys.
  const String& error() const { return _error; }

  /// Asks for a QR code. Refused = the user code is wrong.
  Answer start(const String& userCode);
  /// Text for the QR code.
  String qrText() const { return "tuyaSmart--qrLogin?token=" + _qr; }
  /// true as soon as the QR code is scanned and confirmed.
  bool confirmed();
  /// Fetches all devices. viaHub counts what is behind a Smart Life hub: that does not work here.
  bool devices(std::vector<Found>& found, int& viaHub, const std::function<bool(int done, int total)>& progress);

 private:
  String _user, _qr, _endpoint, _access, _refresh, _error;
  int64_t _time = 0;  // clock of the server
  uint32_t _timeAt = 0;
};

}  // namespace tuya
