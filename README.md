# RoomDeck

**An unofficial touchscreen controller for Sonos, and for the lights, plugs and shutters around it: Shelly, Smart Life and Sonoff iHost. On an inexpensive ready-made board, without soldering.**

Made by **Franky Thys** · [shapecode.be](https://shapecode.be)

![RoomDeck showing Now Playing, Lights and the clock](docs/images/hero.png)

Sonos once sold its own remotes and then stopped. RoomDeck brings the idea back: a small screen on your wall, desk or nightstand that is always on. It controls your music, and since version 0.10 your lights too.

> **Status: version 21, work in progress.** RoomDeck has the same number as the Dutch version it is based on, which runs on a real board at home. That is also where updates over wifi were tested; the English version of that part was compiled and tested in a simulator. An earlier version crashed on the board inside the wifi code. Since version 19 RoomDeck reconnects by itself and remembers the reason, but the cause of that crash is not fixed yet. Found a problem? Please open an issue.

## What it does

### Music (Sonos)

- **Now Playing**: album cover, seek, previous/next, shuffle, repeat, volume and mute
- **Rooms**: see what plays where, pick a group to control, stop everything in one tap
- **Groups**: tick rooms and apply, ungroup, save quick groups
- **Music**: your Sonos favorites, radio stations and Sonos playlists
- **Queue**: play, move, remove, clear
- **Volume**: one slider sets the whole group to the same volume, and every room has its own slider and mute
- **Alarms and sleep timer**
- **Optional: music from an old NAS** that Sonos itself can no longer read

### Lights

- **On and off** with one tap; dimmers get a slider, shutters get up, stop and down, color lights get a color picker
- **By room**: give every device a name and a category, or make your own categories
- **Finds devices by itself** and shows only the ones you choose

| Brand | What works | What does not |
|---|---|---|
| **Shelly** | Plus, Pro, Gen3 and Gen4: switches and dimmers | First generation, and Shellys with a password |
| **Smart Life** (Tuya) | Wifi plugs, switches, shutters and lights | Devices behind a hub (Zigbee, Bluetooth) |
| **Sonoff iHost** | Single switches; door sensors are shown | Devices with several channels |

### And also

- **Screensaver** with a clock and the current cover; the screen switches off when no music plays
- English and Dutch, with a QWERTY, AZERTY or QWERTZ on-screen keyboard
- Everything is set up on the screen itself, nothing in the code
- **Optional: updates over wifi**, so the board can stay on the wall ([how it works](docs/tutorial.md#10-updates-over-wifi))

RoomDeck talks directly to your speakers and devices over your own wifi. There is one exception: to link Smart Life you sign in once over the internet, with a QR code. That fetches the list of devices and their keys, which are stored on the board. After that Smart Life works locally too.

## What you need

| | |
|---|---|
| **Screen** | Guition **JC4827W543C**: a 4.3" touchscreen with an ESP32-S3 already on the back |
| **USB-C cable** | one that carries data, not only power |
| **Power** | any USB phone charger |
| **Speakers** | Sonos speakers on the same network |
| **Lights** (optional) | Shelly, Smart Life or Sonoff iHost on the same network |

> **Mind the last letter.** You need the **C** version (capacitive touch). The R version (resistive) and the N version (no touch) do not work.

That is all the hardware there is.

## Build it

**[Follow the step-by-step tutorial](docs/tutorial.md)**, from an empty board to music and lights. No programming needed: you install some software, copy the settings from a table and press Upload.

Do you have music on a NAS that is too old for Sonos? Read [Music from an old NAS](docs/music-server.md) afterwards.

## A look around

| | |
|---|---|
| ![Rooms](docs/images/05-rooms.png) | ![Groups](docs/images/13-groups.png) |
| ![Music](docs/images/08-music.png) | ![Queue](docs/images/11-queue.png) |
| ![Volume](docs/images/12-volume.png) | ![Alarms](docs/images/06-alarms.png) |
| ![Lights](docs/images/19-lights.png) | ![Choosing a color](docs/images/23-light-color.png) |

The artists, albums, covers and devices in the screenshots are made up.

## For developers

- `firmware/RoomDeck`: the Arduino sketch. The screen runs on core 1 and never waits for the network; all network traffic runs in tasks on core 0.
- `lights.cpp` does Shelly and the list of devices, `ihost.cpp` the Sonoff iHost, and `smartlife.cpp` with the `tuya_*` files Smart Life.
- Signing in to Smart Life uses the same route and the same public client ID as [Home Assistant](https://www.home-assistant.io/integrations/tuya/). It is not an agreement with Tuya, so Tuya could close that route. Linked devices are controlled locally and do not need it.
- `firmware/Updater`: a second, small sketch that receives new firmware over wifi. It has its own part of the memory, so a failed update can always be tried again. `tools/make_update_files.py` combines both sketches and holds the memory layout.
- `music-server`: a small Node.js server without dependencies.
- **Another language?** Copy the Dutch table in [`lang.cpp`](firmware/RoomDeck/lang.cpp) and translate the right-hand column. Pull requests are welcome.

## About the maker

I am Franky Thys, a developer from Belgium. Under the name **Shapecode** I design and build websites, Android apps and custom software. See more of my work at [shapecode.be](https://shapecode.be).

## License

[MIT](LICENSE). The fonts (Instrument Sans, Jost and Source Code Pro) have their own open license, see [`licenses`](licenses).

RoomDeck is an independent hobby project. It is not made, approved or supported by Sonos, Shelly, Tuya, Sonoff or Home Assistant. Sonos is a trademark of Sonos, Inc.; the other names are trademarks of their owners.
