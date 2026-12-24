// Talks to a Sonoff iHost (eWeLink CUBE) through its local open API, without a cloud.
// After a tap on Allow the iHost gives an access code; from then on all devices
// it knows can be controlled from here.
//
// Everything here waits for the network: never call it from the screen.
#pragma once

#include <Arduino.h>
#include <vector>

namespace ihost {

/// A switch or a door sensor of the iHost.
struct Device {
  String serial;
  String name;
  bool sensor = false;  // true = door sensor, read only
  bool online = false;
  bool on = false;      // for a sensor: open
};

/// Address and access code; never show or log the code.
struct Link {
  String host;
  String token;
};

enum class Answer : uint8_t { Ok, Refused, None };  // Refused = the access code is not valid (any more)

/// Searches for the iHost on the network; empty when it is not found.
String find();
/// Asks for an access code. Ok as soon as someone gave permission on the iHost.
Answer askToken(const String& host, String& token);
Answer readDevices(const Link& link, std::vector<Device>& devices);
Answer setPower(const Link& link, const String& serial, bool on);

Link loadLink();
void saveLink(const Link& link);

}  // namespace ihost
