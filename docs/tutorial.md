# Build your own RoomDeck

From an empty board to music. Set aside about an hour; most of it is waiting for the first compile.

1. [Get the right screen](#1-get-the-right-screen)
2. [Install the Arduino software](#2-install-the-arduino-software)
3. [Add the libraries](#3-add-the-libraries)
4. [Download RoomDeck](#4-download-roomdeck)
5. [Choose the board settings](#5-choose-the-board-settings)
6. [Upload](#6-upload)
7. [First start: wifi](#7-first-start-wifi)
8. [Learn your way around](#8-learn-your-way-around)
9. [When something goes wrong](#when-something-goes-wrong)

---

## 1. Get the right screen

Search for **JC4827W543C**, made by Guition. It is a 4.3" touchscreen with the computer (an ESP32-S3) already on the back.

Check two things before you order:

- the name ends in **C**, or the shop says *capacitive touch*
- the resolution is **480 × 272**

You also need a USB-C cable that carries data. Many cables that come with lamps and toys only carry power.

## 2. Install the Arduino software

1. Install the **Arduino IDE** (version 2) from [arduino.cc/en/software](https://www.arduino.cc/en/software).
2. Open it and click the **Boards Manager** icon in the left bar **(1)**.
3. Type `esp32` in the search box **(2)**.
4. At **esp32 by Espressif Systems**, choose version **4.0.0** and click **Install (3)**. This is a large download. When it is done, the button says **Remove**, as in the picture.

![Boards Manager with esp32 4.0.0 installed](images/ide-1-boards-manager.png)

**Not in the list?** Open **File → Preferences**, paste the line below in **Additional boards manager URLs**, click **OK** and search again.

```
https://espressif.github.io/arduino-esp32/package_esp32_index.json
```

Do not confuse it with **Arduino ESP32 Boards**: that is a different package.

## 3. Add the libraries

Click the **Library Manager** icon in the left bar **(1)**. Search for each of these four, choose the version and click **Install**. Pick exactly these versions, because they are the ones RoomDeck was built with.

| Library | Version |
|---|---|
| lvgl | 9.6.1 |
| GFX Library for Arduino | 1.7.0 |
| TAMC_GT911 | 1.0.2 |
| JPEGDEC | 1.8.5 |

If the Arduino IDE asks to install other libraries as well, that is fine. Afterwards it should look like this:

<img src="images/ide-2-libraries.png" width="560" alt="Library Manager with the four libraries installed">

## 4. Download RoomDeck

1. On the main page of this repository, click **Code**, then **Download ZIP**, and unpack it.
2. Go to the folder `firmware/RoomDeck` and copy the file **`lv_conf.h`**.
3. Paste it in your Arduino **`libraries`** folder, *next to* the folder `lvgl` and not inside it. On Windows that is usually `Documents\Arduino\libraries`:

   ```
   Arduino
   └── libraries
       ├── lv_conf.h      <- here
       ├── lvgl
       ├── JPEGDEC
       └── ...
   ```

4. Double-click `firmware/RoomDeck/RoomDeck.ino`. It opens in the Arduino IDE.

Do not skip the `lv_conf.h` step. Without it the screen software cannot be compiled.

## 5. Choose the board settings

This is where most people get stuck, so take it slowly. You choose the board and then change **two** settings. Everything else stays as it is.

### Board and port

1. Connect the board to your computer with the USB cable.
2. At the top of the window, click **Select Board (1)** and then **Select other board and port... (2)**.

![Select Board menu](images/ide-3-select-board.png)

The Arduino IDE may suggest "ESP32 Family Device" or another board by itself. Do not pick that one, because it does not have the settings you need.

3. Type `esp32s3 dev module` **(1)** and choose **ESP32S3 Dev Module (2)**.
4. On the right, choose the port of your board **(3)**. On Windows it is called COM followed by a number, and yours can differ from the picture. On a Mac it starts with `/dev/cu.`, on Linux with `/dev/ttyACM`.
5. Click **OK (4)**.

![Choosing the board and the port](images/ide-4-board-and-port.png)

> **Watch out:** right below it is "ESP32S3 Dev Module **Octal (WROOM2)**". It looks right, but it leaves you with a black screen.

**Several ports and no idea which one?** Unplug the board, see which port disappears, and plug it in again.

### Setting 1: Partition Scheme

This decides how the memory of the board is divided. RoomDeck does not fit in the default layout.

Open **Tools (1)**, go to **Partition Scheme (2)** and choose **Huge APP (3MB No OTA/1MB SPIFFS) (3)**.

![Partition Scheme: Huge APP](images/ide-5-partition-scheme.png)

### Setting 2: PSRAM

This turns on the extra memory on the board. RoomDeck needs it for the screen and the album covers, and it is off by default.

Open **Tools** again, go to **PSRAM (1)** and choose **OPI PSRAM (2)**. Not QSPI PSRAM: that is for other boards.

![PSRAM: OPI PSRAM](images/ide-6-psram.png)

### Check

Open **Tools** once more and compare it with this picture. The three marked lines matter most.

<img src="images/ide-7-check.png" width="640" alt="The Tools menu with all settings correct">

The full list, for when something is different on your computer:

| Tools menu | Should be | |
|---|---|---|
| **Board** | ESP32S3 Dev Module | you choose this |
| **Port** | the port of your board | you choose this |
| USB CDC On Boot | Disabled | default |
| CPU Frequency | 240MHz (WiFi) | default |
| Core Debug Level | None | default |
| USB DFU On Boot | Disabled | default |
| Erase All Flash Before Sketch Upload | Disabled | default |
| Events Run On | Core 1 | default |
| Flash Mode | QIO 80MHz | default |
| Flash Size | 4MB (32Mb) | default |
| JTAG Adapter | Disabled | default |
| Arduino Runs On | Core 1 | default |
| USB Firmware MSC On Boot | Disabled | default |
| **Partition Scheme** | **Huge APP (3MB No OTA/1MB SPIFFS)** | **change this** |
| **PSRAM** | **OPI PSRAM** | **change this** |
| Upload Mode | UART0 / Hardware CDC | default |
| Upload Speed | 921600 | default |
| USB Mode | Hardware CDC and JTAG | default |
| Zigbee Mode | Disabled | default |

If you choose another board later, the Arduino IDE can put these back to their defaults. Check them again before you upload.

## 6. Upload

1. Click the round button with the **arrow** at the top left: **Upload**. The check mark next to it only tests whether everything compiles.
2. Wait. The first time takes several minutes, because everything has to be compiled. After that it goes faster.
3. In the black area at the bottom you first see how much memory RoomDeck uses, and then the upload with percentages.

   ![Sketch uses 58% of program storage space](images/ide-8-compiled.png)

4. When you see `Hard resetting`, it is done. The board restarts and the screen lights up.

**No port, or the upload does not start?** Hold down the **BOOT** button on the board, press **RESET** briefly, and let go of BOOT. Then upload again and press RESET when it is done.

## 7. First start: wifi

The first time, RoomDeck opens the list of wifi networks by itself. Tap yours. It has to be the same network your speakers are on, and it has to be a 2.4 GHz network.

![List of wifi networks](images/01-wifi.png)

Type the password and tap **OK**. For capitals tap **ABC**, for symbols tap **#+=**.

![Typing the wifi password](images/02-wifi-password.png)

RoomDeck now looks for your speakers. That usually takes a few seconds, and up to half a minute on some networks. The password is stored on the board only.

**Another language or keyboard?** Go to **Settings**, scroll down and tap **Language** or **Keyboard**. After changing the language the board restarts.

![Language and keyboard in Settings](images/15-settings-more.png)

## 8. Learn your way around

### Now Playing

![Now Playing with numbers](images/now-playing-numbered.png)

| | |
|---|---|
| **1** | The group you control. Tap it to choose another one |
| **2** | Sleep timer |
| **3** | Drag to seek |
| **4** | Shuffle on or off |
| **5** | Previous track; **next** is on the other side |
| **6** | Play or pause |
| **7** | Repeat: off, everything, one track |
| **8** | Mute |
| **9** | Volume of the whole group |

Orange means *on*. With live radio there is nothing to skip, so those buttons turn gray.

### Rooms

![Rooms](images/05-rooms.png)

Every card is a group. Tap a card to control it. Tap the button on the right to change which rooms belong to it. **Stop all** pauses the music everywhere; a TV keeps playing.

### Groups

![Groups](images/13-groups.png)

Tick the rooms you want together and tap **Apply**. Nothing changes until you do.

- **Everywhere** ticks all rooms.
- **Save** keeps the ticked rooms as a quick group, so next time it is one tap and Apply.
- **Ungroup** puts every room on its own again.

Untick the room the music comes from and the music moves along to the other rooms.

### Music and queue

![Music](images/08-music.png)

Your favorites, radio stations and playlists from the Sonos app appear here by themselves. Add something as a favorite in the Sonos app, and it shows up.

![Queue](images/11-queue.png)

In the queue you tap a track to play it, move it with the arrows or remove it.

### Volume

![Volume](images/12-volume.png)

On the left the whole group, on the right every room. The speaker button mutes one room.

### Alarms

![Alarms](images/06-alarms.png)

Tap the alarm clock in **Rooms**. These are real Sonos alarms: they also appear in the Sonos app, and they go off even when RoomDeck is unplugged.

![New alarm](images/07-new-alarm.png)

Tap **+** for a new one. Choose no day at all, and it rings once.

### Sleep timer and screensaver

![Sleep timer](images/04-sleep-timer.png)

After 30 seconds without touch the screen dims and shows a clock. The first tap only wakes the screen. You can turn both off in **Settings**.

![Screensaver](images/16-screensaver.png)

---

## When something goes wrong

| What you see | What to do |
|---|---|
| **Black screen**, and the computer keeps making the USB sound | The board keeps restarting. Check step 5, above all **Board** and **PSRAM**, and upload again. Still black? Set **Flash Mode** to **DIO 80MHz** and try once more |
| **"No PSRAM"** on the screen | Set **PSRAM** to **OPI PSRAM** and upload again |
| `JPEGDEC.h: No such file or directory` | A library is missing. Go back to step 3 |
| Errors about `lv_conf.h` or LVGL fonts | `lv_conf.h` is not in the right place. Go back to step 4 |
| `Sketch too big` | Set **Partition Scheme** to **Huge APP** |
| **"No GT911 touch controller found"** | You probably have the R or N version of the board |
| My network is not in the list | RoomDeck only sees 2.4 GHz networks. Tap the round arrows to search again |
| It stays on "Looking for speakers" | Board and speakers must be on the same network, so not on a guest network |
| A button does not react where I press | Turn on **Show touch point** at the bottom of Settings to see what the board feels |

Still stuck? Open an issue and mention the version number (top right in **Settings**) and what you see on the screen.

---

RoomDeck is made by **Franky Thys**, [shapecode.be](https://shapecode.be).
