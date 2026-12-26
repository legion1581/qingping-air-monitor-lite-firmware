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
