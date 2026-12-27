# Emulator

Runs the **same firmware code** as the real monitor on your PC, with the whole board around it. Test here
first: a bad build on the real device can mean opening the case.

![The emulator page](../assets/emulator.gif)

## Start it

You need Linux with **Docker**, **Node 18+** and **rsync**.

```sh
tools/dev.sh qemu     # once, about 5 minutes
tools/dev.sh fw       # build the firmware
tools/dev.sh image    # make the flash image
tools/dev.sh sim      # run it
```

- **The emulator:** http://127.0.0.1:8080
- **The monitor's own web page:** http://127.0.0.1:18080

After changing the code, repeat the last three.

## Use it

| To do this | Do that |
|---|---|
| Change page | drag along the touch strip, or press ← / → |
| Tap or hold | click the strip's ends or middle |
| Press the back button | click it, or press space |
| Switch off | unplug USB, then hold the button for 2 seconds |
| Change the air | move the room sliders |
| Change the firmware | pick one in the Power card |
| Start fresh | **Restore flash** |

## Options

| Command | What it does |
|---|---|
| `tools/btvirt.sh start` | adds virtual Bluetooth; run it before `sim` (needs sudo) |
| `EFUSE=/path/cgdn1-backup-efuse.bin tools/dev.sh sim` | uses your own monitor's chip data, from the [backup](install.md) |
| `tools/dev.sh sim --wifi-ssid NAME` | renames the emulated Wi-Fi (default `CGDN1-Sim`, no password) |
| `tools/dev.sh stock BACKUP.bin` | adds the original firmware, from your own backup |

> ⚠️ `stock` patches its copy of the original firmware for the emulator. Never flash that copy to a real monitor.

## What it can't show

- Real radio: Wi-Fi and Bluetooth are emulated, so range and interference are not.
- HomeKit's certified pairing: the Apple chip is only a stub.
- Real sensors, fan and battery charging: these are models.

---

How it works, the original firmware in the emulator, and the source layout: [emulator-details.md](emulator-details.md).
