# Music from an old NAS

Sonos can play music from a NAS, but not from every NAS. Many older ones only speak SMB1, an outdated way of sharing files that Sonos no longer accepts. The music server in this repository solves that: it reads your NAS and hands the music to Sonos over plain HTTP.

You need a computer that stays on while you listen: a PC, a home server or a Raspberry Pi.

![Albums on the NAS](images/09-nas-albums.png)

## 1. Start the server

1. Install [Node.js](https://nodejs.org) (version 16 or newer).
2. Open a terminal in the folder `music-server` and start it with the folder that holds your music:

   ```
   node server.js "D:\Music"
   ```

   On Windows a network folder works too:

   ```
   node server.js "//192.168.0.10/Music"
   ```

3. The first time it reads all your folders, which can take a few minutes. After that it starts at once. Keep the window open.

Windows may ask whether Node.js may use the network. Allow it, otherwise the speakers cannot reach your music.

New music? Send a `POST` to `/api/rescan`, or delete `index.local.json` and restart.

## 2. Tell RoomDeck where it is

1. Find the IP address of that computer: `ipconfig` on Windows, `hostname -I` on Linux.
2. In **Settings**, scroll down and tap **Music server (NAS)**.
3. Type the address, for example `192.168.0.10`. The port `:8970` is added for you.

**My NAS** now appears in **Music**. Leave the address empty to hide it again.

Give the computer a fixed address in your router, otherwise RoomDeck loses it one day.

## 3. Play

| | |
|---|---|
| ![An album](images/10-nas-album.png) | ![Search results](images/18-nas-results.png) |
| Tap a track to play from there, or **+** to add it to the queue | Search finds artists, albums and tracks at once |

## How your files should be named

The server looks at folder and file names, not at ID3 tags. These names are understood:

| Folder | |
|---|---|
| `Artist - Album` | |
| `ARTIST__ALBUM` | |
| `Album` | shown under *Various artists* |

| File | |
|---|---|
| `01-Artist-Title.mp3` | |
| `01 - Title.mp3` | |
| `Artist - 01 - Title.mp3` | |

The first picture in a folder becomes the cover.

## Good to know

- Anyone in your home network can open the server. Do not make it reachable from the internet.
- Sonos playlists that point to old files on your NAS work again: RoomDeck looks up every track by its file name.
- Recent versions of Windows have SMB1 turned off. If Windows Explorer cannot open your NAS, turn on *SMB 1.0/CIFS Client* under *Turn Windows features on or off*. SMB1 is old and unsafe, so only do this on a home network you trust.
- An alarm with music from the NAS needs the server to be on.

---

RoomDeck is made by **Franky Thys**, [shapecode.be](https://shapecode.be).
