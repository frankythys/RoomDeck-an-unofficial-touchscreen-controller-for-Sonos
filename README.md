# RoomDeck

**An unofficial touchscreen controller for Sonos, on an inexpensive ready-made board. No soldering, no cloud, no phone.**

Made by **Franky Thys** · [shapecode.be](https://shapecode.be)

![RoomDeck showing Now Playing, Rooms and the clock](docs/images/hero.png)

Sonos once sold its own remotes and then stopped. RoomDeck brings the idea back: a small screen on your wall, desk or nightstand that is always on and does one thing well.

> **Status: 0.9, work in progress.** The interface and all speaker commands have been tested in a simulator. An earlier Dutch version runs on the real board at home; this English version is still being tested on hardware. Found a problem? Please open an issue.

## What it does

- **Now Playing**: album cover, seek, previous/next, shuffle, repeat, volume and mute
- **Rooms**: see what plays where, pick a group to control, stop everything in one tap
- **Groups**: tick rooms and apply, ungroup, save quick groups
- **Music**: your Sonos favorites, radio stations and Sonos playlists
- **Queue**: play, move, remove, clear
- **Volume**: for the group and per room, with mute per room
- **Alarms and sleep timer**
- **Screensaver** with a clock and the current cover
- **Optional: music from an old NAS** that Sonos itself can no longer read
- English and Dutch, with a QWERTY, AZERTY or QWERTZ on-screen keyboard

Everything stays inside your own network. RoomDeck talks directly to your speakers.

## What you need

| | |
|---|---|
| **Screen** | Guition **JC4827W543C**: a 4.3" touchscreen with an ESP32-S3 already on the back |
| **USB-C cable** | one that carries data, not only power |
| **Power** | any USB phone charger |
| **Speakers** | Sonos speakers on the same network |

> **Mind the last letter.** You need the **C** version (capacitive touch). The R version (resistive) and the N version (no touch) do not work.

That is all the hardware there is.

## Build it

**[Follow the step-by-step tutorial](docs/tutorial.md)**, from an empty board to music. No programming needed: you install some software, copy the settings from a table and press Upload.

Do you have music on a NAS that is too old for Sonos? Read [Music from an old NAS](docs/music-server.md) afterwards.

## A look around

| | |
|---|---|
| ![Rooms](docs/images/05-rooms.png) | ![Groups](docs/images/13-groups.png) |
| ![Music](docs/images/08-music.png) | ![Queue](docs/images/11-queue.png) |
| ![Volume](docs/images/12-volume.png) | ![Alarms](docs/images/06-alarms.png) |

The artists, albums and covers in the screenshots are made up.

## For developers

- `firmware/RoomDeck`: the Arduino sketch. The screen runs on core 1 and never waits for the network; all Sonos traffic runs in a task on core 0.
- `music-server`: a small Node.js server without dependencies.
- **Another language?** Copy the Dutch table in [`lang.cpp`](firmware/RoomDeck/lang.cpp) and translate the right-hand column. Pull requests are welcome.

## About the maker

I am Franky Thys, a developer from Belgium. Under the name **Shapecode** I design and build websites, Android apps and custom software. See more of my work at [shapecode.be](https://shapecode.be).

## License

[MIT](LICENSE). The fonts (Instrument Sans, Jost and Source Code Pro) have their own open license, see [`licenses`](licenses).

RoomDeck is an independent hobby project. It is not made, approved or supported by Sonos. Sonos is a trademark of Sonos, Inc.
