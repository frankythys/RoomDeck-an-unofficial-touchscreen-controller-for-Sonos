// Talks over your own wifi to Smart Life devices (Tuya, protocol 3.1 to 3.5), without a cloud.
// Every device has its own key; it comes from tuya_cloud, once.
//
// Everything here waits for the network: never call it from the screen.
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <functional>
#include <vector>

namespace tuya {

/// Value of a data point, as text.
struct Value {
  int dp;
  String text;
};
typedef std::vector<Value> Values;

/// nullptr when the data point is not included.
const String* valueOf(const Values& values, int dp);

/// What is needed to reach a device; never show or log the key.
struct Address {
  String id;
  String key;
  String host;
  String version;      // "3.3"; empty until the device has announced itself
  bool other = false;  // wants a different question for its state
};

/// Reads the states. dps are the data points we use. why tells why it failed.
/// As soon as hurry becomes true the question stops: something more urgent is waiting.
bool readValues(Address& a, const std::vector<int>& dps, Values& values, String& why,
                const std::function<bool()>& hurry);
/// Sends data points as JSON, like {"1":true}. values gets what the device reports back right away.
bool writeValues(const Address& a, const String& dps, Values& values, String& why);

/// Listens for devices that announce themselves on the network.
class Finder {
 public:
  void open();
  void close();
  /// How many announcements came in, and how many of those were readable.
  int heard = 0, understood = 0;
  /// Next announcement: id, address and version. false when there is none now.
  bool next(Address& found);

 private:
  WiFiUDP _udp[3];
  bool _open = false;
  uint32_t _askedAt = 0, _openedAt = 0;
  void ask();
};

}  // namespace tuya
