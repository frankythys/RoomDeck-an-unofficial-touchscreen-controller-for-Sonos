"""Makes the files for updates over wifi from the two exported Arduino sketches.

First choose Sketch > Export Compiled Binary in the Arduino IDE, for RoomDeck and
for Updater. Then run this script; it needs nothing but Python 3. The result is in
the folder update_files:

  roomdeck_start.bin     startup code and memory layout  (USB, address 0x0)
  roomdeck_firmware.bin  updater and RoomDeck            (USB, address 0xe000)
  roomdeck_wifi.bin      RoomDeck only                   (over wifi)

The two USB files leave the part with your wifi and settings alone.
"""
import hashlib
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = "build/esp32.esp32.esp32s3"

# Name, type, subtype, address, size. Wifi and settings (nvs) stay where they always were.
LAYOUT = [
    ("nvs", 1, 0x02, 0x9000, 0x5000),
    ("otadata", 1, 0x00, 0xE000, 0x2000),
    ("updater", 0, 0x00, 0x10000, 0x140000),
    ("roomdeck", 0, 0x10, 0x150000, 0x2A0000),
    ("coredump", 1, 0x03, 0x3F0000, 0x10000),
]


def partition_table():
    rows = b"".join(
        struct.pack("<2sBBII16sI", b"\xaa\x50", kind, sub, at, size, name.encode(), 0)
        for name, kind, sub, at, size in LAYOUT
    )
    return (rows + b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(rows).digest()).ljust(0x1000, b"\xff")


def read(sketch, name):
    path = ROOT / "firmware" / sketch / BUILD / name
    if not path.exists():
        raise SystemExit(f"Not found: {path}\nOpen {sketch} in the Arduino IDE and choose Sketch > Export Compiled Binary.")
    return path.read_bytes()


def main():
    roomdeck = read("RoomDeck", "RoomDeck.ino.bin")
    updater = read("Updater", "Updater.ino.bin")
    bootloader = read("RoomDeck", "RoomDeck.ino.bootloader.bin")
    first_choice = read("RoomDeck", "boot_app0.bin")  # makes the board start RoomDeck
    for name, data, room in (("Updater", updater, 0x140000), ("RoomDeck", roomdeck, 0x2A0000), ("Startup code", bootloader, 0x8000)):
        if len(data) > room:
            raise SystemExit(f"{name} is too large: {len(data)} bytes, there is room for {room}.")
    out = ROOT / "update_files"
    out.mkdir(exist_ok=True)
    (out / "roomdeck_start.bin").write_bytes(bootloader.ljust(0x8000, b"\xff") + partition_table())
    (out / "roomdeck_firmware.bin").write_bytes(first_choice.ljust(0x2000, b"\xff") + updater.ljust(0x140000, b"\xff") + roomdeck)
    (out / "roomdeck_wifi.bin").write_bytes(roomdeck)
    print(f"Done: {out}")


if __name__ == "__main__":
    main()
