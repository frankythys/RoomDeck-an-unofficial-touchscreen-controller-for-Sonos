# Build your own RoomDeck

From an empty board to music and lights. Set aside about an hour; most of it is waiting for the first compile.

1. [Get the right screen](#1-get-the-right-screen)
2. [Install the Arduino software](#2-install-the-arduino-software)
3. [Add the libraries](#3-add-the-libraries)
4. [Download RoomDeck](#4-download-roomdeck)
5. [Choose the board settings](#5-choose-the-board-settings)
6. [Upload](#6-upload)
7. [First start: wifi](#7-first-start-wifi)
8. [Learn your way around](#8-learn-your-way-around)
9. [Link your lights](#9-link-your-lights): Shelly, Smart Life and Sonoff iHost
10. [Updates over wifi](#10-updates-over-wifi) (optional)
11. [When something goes wrong](#when-something-goes-wrong)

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

**Updating from version 0.9?** Copy `lv_conf.h` again and replace the old one, because it has changed. Your wifi and settings stay on the board.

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

   ![Memory use after compiling](images/ide-8-compiled.png)

   The picture is from version 0.9. The current version is larger and uses about 69%.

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
| **9** | Volume: sets every room in the group to the same volume |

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

When you add a room, all rooms in the group start at the volume of the room the music comes from.

Untick the room the music comes from and the music moves along to the other rooms.

### Music and queue

![Music](images/08-music.png)

Your favorites, radio stations and playlists from the Sonos app appear here by themselves. Add something as a favorite in the Sonos app, and it shows up.

![Queue](images/11-queue.png)

In the queue you tap a track to play it, move it with the arrows or remove it.

### Volume

![Volume](images/12-volume.png)

The slider on the left sets every room in the group to the same volume. On the right you change one room at a time. The speaker button mutes one room.

### Alarms

![Alarms](images/06-alarms.png)

Tap the alarm clock in **Rooms**. These are real Sonos alarms: they also appear in the Sonos app, and they go off even when RoomDeck is unplugged.

![New alarm](images/07-new-alarm.png)

Tap **+** for a new one. Choose no day at all, and it rings once.

### Sleep timer and screensaver

![Sleep timer](images/04-sleep-timer.png)

After 30 seconds without touch the screen dims and shows a clock. The first tap only wakes the screen. You can turn both off in **Settings**.

When the room you control plays no music, the screen switches off completely after 2 minutes. Tap it to wake it up. It also comes back, dimmed, when music starts. To choose another time, or never, tap **Screen off without music** in **Settings**.

![Screensaver](images/16-screensaver.png)

## 9. Link your lights

You can skip this if you only want music. Everything happens on the screen, and your devices have to be on the same network as RoomDeck.

Tap **Lights** in the menu and then **Choose lights**. RoomDeck starts looking right away.

![Choose lights](images/21-choose-lights.png)

The switch on the right decides whether a device appears on the Lights screen.

### Shelly

There is nothing to link: your Shellys appear in the list by themselves. A Shelly with several outputs gets one line per output.

This works with Plus, Pro, Gen3 and Gen4. It does not work with the first generation, or with a Shelly that has its own password. RoomDeck says so in the list.

### Smart Life

RoomDeck needs the list of your devices and their keys once. You get them with the Smart Life app:

1. In the app, go to **Me**, tap the **gear** and open **Account and Security**. Your **User Code** is there.
2. On RoomDeck, tap **Smart Life** and then **Enter code**. Type the code exactly as shown, with the same capitals.
3. A QR code appears. In the app, go back to the home screen, tap **+**, choose **Scan** and scan it.
4. Confirm in the app. RoomDeck now fetches your devices.

![Smart Life steps](images/24-smart-life.png)

![QR code for Smart Life](images/25-smart-life-qr.png)

You need the internet only for these steps. After that RoomDeck controls the devices over your own wifi. It does not keep your sign-in, only the devices and their keys.

- Devices behind a Smart Life hub (Zigbee or Bluetooth) do not work.
- Did you add a new device, or remove one and add it again? Then repeat these steps, because it has a new key.

### Sonoff iHost

1. In **Choose lights**, find the line **Link iHost** and tap it.
2. Open `http://ihost.local` in the browser of your computer and tap **Allow** within 5 minutes.

Your Sonoff switches now appear in the list. Door sensors do too, but they only show open or closed. Sonoffs that are not connected to an iHost do not work, and neither do devices with several channels.

### Names and rooms

Tap a device in **Choose lights** to give it a name and a category. **+ New** makes a category of your own.

![Name and category](images/22-device.png)

On the Lights screen the categories are on the left. Only categories with a device in them are shown. **Back** brings you back to the music.

![Lights in one room](images/20-lights-room.png)

- An orange icon means *on*.
- Dimmers have a slider, shutters have up, stop and down.
- With a color light, tap the colored circle to choose a color.

![Choosing a color](images/23-light-color.png)

## 10. Updates over wifi

Optional. Normally you update RoomDeck with the USB cable, as in step 6. If the board hangs on a wall, you can put a small updater next to RoomDeck. After that, new versions go over wifi.

You need [Python 3](https://www.python.org/downloads/) on your computer.

### Make the files

1. Open `firmware/RoomDeck/RoomDeck.ino` in the Arduino IDE, with the settings of step 5. Choose **Sketch → Export Compiled Binary** and wait until it is done.
2. Do the same with `firmware/Updater/Updater.ino`. Check the settings of step 5 there too.
3. Open a command window in the folder `tools` and run `python make_update_files.py`. The files appear in the folder `update_files`.

### Once with the USB cable

The memory of the board gets a new layout, and that only works over USB. Your wifi, lights and settings stay on the board.

On Windows, run this in the folder `tools`, with the port of your own board:

```
upload_usb.bat COM4
```

On a Mac or Linux, install esptool with `pip install esptool` and run this in the folder `update_files`:

```
esptool --chip esp32s3 --port YOUR_PORT write-flash 0x0 roomdeck_start.bin 0xe000 roomdeck_firmware.bin
```

Press **RESET** on the board afterwards.

### Every next version

1. Download the new version, export **RoomDeck** and **Updater** again and run `make_update_files.py`.
2. On the screen, go to **Settings**, scroll down and tap **Update over wifi** twice.

   ![Update over wifi in Settings](images/26-settings-update.png)

3. The board restarts in the updater and shows a code.

   ![The updater with a code](images/27-update.png)

4. On Windows, start `tools/upload_wifi.bat` and type the code. If your computer cannot find the board, type the address on the screen.

   On a Mac or Linux, run this in the folder `update_files`, with your own code:

   ```
   curl -H "Expect:" -H "X-Code: 482913" --data-binary @roomdeck_wifi.bin http://roomdeck.local/update
   ```

The board first receives and checks the whole file, and only then replaces the old version. If the power fails while it is saving, the board starts in the updater again and you can send the file once more. The same happens when a new version crashes within its first 15 seconds.

- **Back to RoomDeck** leaves the updater without changing anything.
- Do not switch the board off in the first 15 seconds after an update. If you do, it opens the updater; tap **Back to RoomDeck**.
- The updater itself does not change over wifi, only over USB.
- After a normal **Upload** from the Arduino IDE the updater is gone, and so is the line in **Settings**. Run `upload_usb.bat` again to bring it back.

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
| A light says **No answer** | Check that it has power and is on the same network. RoomDeck keeps trying by itself |
| My Shelly is not in the list | Tap the round arrows in **Choose lights**. Some routers block devices from finding each other; look for *AP isolation* or *client isolation* and turn it off |
| **"Smart Life does not accept this user code"** | Check capitals and digits. The code is in the app under **Me**, gear, **Account and Security** |
| **"The QR code has expired"** | Enter the code again and scan the new QR code |
| A Smart Life device does not respond | Open **Choose lights**, **Smart Life**. At the bottom you see how many devices were found and the reason. With *wrong key*, link Smart Life again |
| The iHost does not link | Open `http://ihost.local` and tap **Allow** within 5 minutes. The iHost needs a recent version of its software |
| The wifi drops, or the board restarts by itself | RoomDeck reconnects by itself, usually within a minute. At the bottom of **Settings** you find **Last problems**. Copy those lines when you open an issue; they never contain passwords or names |
| **Update over wifi** is not in Settings | The updater is not on the board. Follow [step 10](#10-updates-over-wifi) |
| The screen says **"RoomDeck did not start properly"** | Tap **Back to RoomDeck**. If the message comes back, send a version that worked, over wifi or USB |
| A button does not react where I press | Turn on **Show touch point** at the bottom of Settings to see what the board feels |

Still stuck? Open an issue and mention the version number (top right in **Settings**) and what you see on the screen.

---

RoomDeck is made by **Franky Thys**, [shapecode.be](https://shapecode.be).
