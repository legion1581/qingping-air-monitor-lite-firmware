# Installing: the details

The steps are in [install.md](install.md). This page explains what happens behind them.

## Release files

| File | For |
|---|---|
| `.ota.bin` | the first install, from the original firmware |
| `.bin` | the web page's Install from File, or `ota_push.py` |
| `.bin.gz` | the same, a third smaller (units on 0.3.1 or later) |

## Why over Wi-Fi

The USB-C port is power only and the serial port is inside the glued case. So everything goes through the
original firmware's own network update: an MQTT "type-23" push, a method published by
[nemethhh](https://github.com/nemethhh/esphome-qingping-cgdn1). It writes to the spare slot and restarts into
it. The running slot, the bootloader and the unit's own data stay as they are.

An original firmware that has been up for a long time can stall its download at 99 %, so restart it right
before a push. It stays on the original firmware until the whole image is in.

## The backup tool

`reader/` is a small app that joins Wi-Fi, reads the whole 4 MB flash and the eFuses, and sends both to
`tools/dump_receiver.py` on the PC (TCP 8071).

- **Two files:** `cgdn1-backup.bin` is the flash. `cgdn1-backup-efuse.bin` is eFuse blocks 0-3: chip revision,
  package ID, MAC and calibration. The eFuses are in the chip, so a flash dump alone misses them
  ([why that matters](hardware.md#package-id-3)). They are only read, never written.
- **It can't leave the unit stuck.** Once both checksums match and the files are saved, it switches back to
  the slot that installed it. If nothing is confirmed within 15 minutes, it does the same. That switch is its
  only write to the flash.
- **It stays in the spare slot** until the next update.

**On a unit that already runs this firmware**, start the receiver, then run
`python3 tools/ota_push.py HOST ~/.cache/qingping_cgdn1/reader-real.bin --no-wait`. It takes under a minute.

**To rehearse it in the emulator:** `tools/dev.sh reader`, then
`tools/dev.sh dumptest stock-clean.bin.pristine`. It compares the backup byte for byte and checks that the
original firmware starts again.

**To run the emulator with your unit's eFuses:** `EFUSE=/path/cgdn1-backup-efuse.bin tools/dev.sh sim`.

## The trial run

`firmware/main/probe.c`. The first thing it does is point the next start back at the original firmware. It
sends its log to the PC (TCP 8073), resets itself if anything hangs for 90 seconds, and returns to the
original firmware after 10 minutes. It uses the network and PC address from the backup step.

## Going back

The original firmware comes from your own backup; there is no download for it. `skip=16` cuts out the first
slot, `skip=496` the second. The backup tool sits in one of them, which is why the name is checked.
The original firmware keeps its settings, so it looks for your PC until you set it up again.

## With the case open

Use `esptool` over UART0 (GPIO1/GPIO3, with GPIO0 low for download mode). Keep the original bootloader and
partition table: write the app to a slot and point otadata at it. `espefuse --port PORT summary` shows the
eFuses.
