// Controls Shellys (Plus, Pro, Gen3 and Gen4), the devices of a Sonoff iHost and Smart Life-
// devices (see smartlife.h) over your own wifi, without a cloud.
// The screen never talks to a device itself: it reads the state and leaves
// wishes behind. A task of its own on core 0 does all network traffic.
#pragma once

#include <Arduino.h>
#include <atomic>
#include <vector>

namespace lights {

enum class Kind : char {
  Switch = 's',  // output of a Shelly
  Light = 'l',   // dimmable output of a Shelly
  Hub = 'h',     // switch through the iHost
  Sensor = 'd',  // door sensor through the iHost, read only
  Socket = 't',  // Smart Life plug or switch
  Cover = 'c',   // Smart Life shutter
  White = 'w',   // Smart Life dimmable light
  Colour = 'k'   // Smart Life color light
};

static const int kNoHue = -1;  // white light

/// An output of a Shelly, or a device of the iHost or Smart Life.
struct Lamp {
  String mac;  // with the iHost and Smart Life: the number of the device
  Kind kind = Kind::Switch;
  int channel = 0;
  String host;  // only for a Shelly
  String model;
  String name;
  String group;        // category, empty = none
  bool shown = false;  // is on the Lights screen
  bool online = false;
  bool on = false;     // for a sensor: open
  int brightness = 0;  // 1..100, only when dimmable()
  int hue = kNoHue;    // 0..359, only for Colour
  int move = 0;        // last command to a shutter: 1 = up, 0 = stopped, -1 = down

  bool dimmable() const { return kind == Kind::Light || kind == Kind::White || kind == Kind::Colour; }
  bool viaHub() const { return kind == Kind::Hub || kind == Kind::Sensor; }
  bool viaLife() const {
    return kind == Kind::Socket || kind == Kind::Cover || kind == Kind::White || kind == Kind::Colour;
  }
  bool isShelly() const { return !viaHub() && !viaLife(); }
  String id() const { return mac + "/" + (char)kind + String(channel); }
};

/// State of the iHost.
enum class Hub : uint8_t {
  None,     // none found
  Found,    // found, not linked yet
  Pairing,  // waiting for permission on the iHost
  Linked
};

struct State {
  std::vector<Lamp> lamps;
  bool searching = false;
  bool searched = false;
  int locked = 0;  // found, but with a password on the Shelly
  int old = 0;     // found, but first generation
  Hub hub = Hub::None;
};

/// Goes up as soon as the state changes.
extern std::atomic<uint32_t> version;

State state();

/// Reads the saved lights and starts the background task.
void begin();

/// Tells whether the Lights screen is open; states are only followed while it is.
void setOpen(bool open);

// ---- Commands (return right away) ----
void search();
/// Asks the iHost for access; someone has to tap Allow there.
void pairHub();
void setOn(const String& id, bool on);
/// Dims and also turns the light on.
void setBrightness(const String& id, int brightness);
/// Colors and also turns the light on; kNoHue = white.
void setHue(const String& id, int hue);
/// Shutter: 1 = up, 0 = stop, -1 = down.
void moveCover(const String& id, int move);
void setShown(const String& id, bool shown);
void setName(const String& id, const String& name);
/// Puts a light in a category; empty = none.
void setGroup(const String& id, const String& group);

// ---- For the background task of smartlife.cpp ----

/// Wanted state of a light. Only the last one per light counts.
struct Wish {
  String id;
  bool on = false;
  int brightness = -1;  // -1 = do not change
  bool light = false;   // brightness or color was chosen, not only on or off
  int hue = kNoHue;
  int move = 0;
};

bool takeLifeWish(Wish& w);
/// True when a wish is waiting for another Smart Life device than this one.
bool lifeWishWaits(const String& mac);
/// Reports how a wish ended.
void finishWish(const String& id, bool ok);
/// Updates the states of a Smart Life device.
void reportLife(const String& mac, const std::vector<Lamp>& outputs);
/// Replaces the list of Smart Life devices; name and tick of known ones stay.
void replaceLife(const std::vector<Lamp>& found);

}  // namespace lights
