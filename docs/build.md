# Building

Needs Docker and rsync on Linux; the first build downloads the toolchain image.

```sh
RELEASE=1 tools/dev.sh fw  # for a real unit -> ~/.cache/qingping_cgdn1/cgdn1-release.bin
tools/dev.sh fw            # for the emulator -> ~/.cache/qingping_cgdn1/cgdn1.bin
```

Install your build on a unit that already runs this firmware:

```sh
python3 tools/ota_push.py airmonitor-xxxx.local ~/.cache/qingping_cgdn1/cgdn1-release.bin
```

**Keep ESP-IDF at exactly 5.5.7** (the build uses it by itself). This ESP32 reports a package ID
that no upstream ESP-IDF knows, and without the project's PSRAM fix the firmware stops at start-up:
see [hardware.md](hardware.md), "Package ID 3".

To run the emulator build, see [emulator.md](emulator.md).

## Inside the firmware

**JSON API.** Described in `firmware/components/web/web.h`. With an admin password set, changes need HTTP
basic auth (user `admin`).

**Update files.** `python3 tools/ota_push.py HOST cgdn1-<version>.bin` updates from a PC. Since 0.3.1 the
device also takes `.bin.gz`, about a third smaller, and unpacks it while writing the slot. It only accepts
this firmware's images.

**HomeKit check.** `tools/hap_pair_check.py HOST --code CODE` checks the certified pairing without pairing.

**Bluetooth proxy.** ESPHome API on port 6053.

**Setup access point.** `AirMonitor-XXXX`, with its page at http://192.168.4.1.

**Memory.** Most task stacks live in PSRAM. Calls that must run from internal RAM (flash, Wi-Fi, Bluetooth
controller) go through two small workers. About 140 KB of internal RAM stays free with the Bluetooth proxy on.

**Artwork.** Fonts, digit styles, icons and logo (33 KB) are stored compressed in the app slot (6.6 KB,
`tools/pack_assets.py` at build time) and unpacked into PSRAM at start-up.

**Partitions.** The original partition table and bootloader stay. The firmware uses the two app slots, the
original `nvs` (own namespaces) and unused space in the `test` partition for history. See "Flash use" in
[hardware.md](hardware.md).
