# Custom firmware for the Qingping Air Monitor Lite (CGDN1)

![Air Monitor Lite (CGDN1) custom firmware](assets/hero.jpg)

[![Latest release](https://img.shields.io/github/v/release/legion1581/qingping-air-monitor-lite-firmware?style=flat-square&label=release&color=2ea44f)](https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases/latest)
[![ESP32-WROVER-B](https://img.shields.io/badge/ESP32--WROVER--B-E7352C?style=flat-square&logo=espressif&logoColor=white)](docs/hardware.md)
[![ESP-IDF 5.5.7](https://img.shields.io/badge/ESP--IDF-5.5.7-E7352C?style=flat-square&logo=espressif&logoColor=white)](docs/build.md)
[![MIT licence](https://img.shields.io/badge/licence-MIT-blue?style=flat-square)](LICENSE)
<br>
[![Apple HomeKit](https://img.shields.io/badge/Apple_HomeKit-F89821?style=flat-square&logo=apple&logoColor=white)](docs/firmware.md#homekit)
[![Home Assistant](https://img.shields.io/badge/Home_Assistant-18BCF2?style=flat-square&logo=homeassistant&logoColor=white)](docs/firmware.md#home-assistant)
[![MQTT](https://img.shields.io/badge/MQTT-660066?style=flat-square&logo=mqtt&logoColor=white)](docs/firmware.md#home-assistant)
[![Bluetooth proxy](https://img.shields.io/badge/Bluetooth_proxy-0082FC?style=flat-square&logo=bluetooth&logoColor=white)](docs/firmware.md#home-assistant)
[![No cloud](https://img.shields.io/badge/No_cloud-555?style=flat-square)](docs/firmware.md)

Replaces the original firmware of the air monitor. Everything runs on your own network: no cloud,
no account, no app.

- 🏠 **Apple Home**: certified HomeKit pairing, using the board's own hardware Apple MFi chip
- 🔌 **Home Assistant**: MQTT, and a Bluetooth proxy for the devices nearby
- 🌐 **Web page**: live readings, 30 days of history, every setting
- 📟 **New screen**: tiles, a page per reading, weather, graphs, and [seven games](docs/games.md)
- ⬆️ **Easy updates**: one tap, straight from this repository

## 🚀 Install from your browser

<a href="https://qingping-aqm-lite.robolegion.com/"><img src="assets/install-button.svg" width="330" alt="Install from your browser"></a>

**No tools, no command line, no opening the case.** Open the page in Chrome or Edge and follow five steps:

<img src="assets/web-installer.gif" width="380" align="right" alt="The web installer: Wi-Fi, touch strip, board check, backup, install and the web dashboard">

1. **Plug in** the monitor
2. **Enter your Wi-Fi**
3. **Hold the touch strip** to start pairing
4. **Check and back up**: it makes sure your monitor is supported, then you save one zip with the full flash and the eFuses
5. **Install** the latest release, then open the monitor's web dashboard from the page

If the check finds a different board, it installs nothing.

| Original firmware | Supported |
|---|---|
| 4.8.5, 4.5.8, 4.3.4 | ✅ yes |
| 4.2.1 (extra microcontroller) | ❌ no |
| any other | ❌ no |

⚠️ Experimental. Tested on original firmware 4.8.5. [More about installing](docs/install.md)

<br clear="right">

## A look at it

<table><tr>
<td width="57%"><img src="assets/demo.gif" alt="On the device: start-up logo, turning tiles, a page per reading with trend arrows, weather, settings, typing a Wi-Fi password, three of the games and an update"></td>
<td width="43%"><img src="assets/web-tour.gif" alt="The web page: live readings, history graphs, settings, status and dark mode"></td>
</tr><tr>
<td align="center"><b>On the device</b></td><td align="center"><b>The web page</b></td>
</tr></table>

## Get started

| You have | Do this |
|---|---|
| The original firmware | **[Install from your browser](https://qingping-aqm-lite.robolegion.com/)**, or [with a Linux PC](docs/install.md) |
| This firmware already | On its web page: **Status → Software Update** |
| A change to test | [Run it in the emulator](#full-emulator) before it goes on the device |

## Full emulator

**Test everything before you flash it.** A bad build can mean opening the case to recover the device, and
that is hard to do. The emulator runs the same firmware code on your PC, with the whole board around it.

![The emulator: touch strip, room controls, battery, button and a live boot log](assets/emulator.gif)

- **Use it like the real thing**: screen, status light, touch strip and button
- **Change the air**: sliders for CO₂, temperature, humidity, dust and battery
- **Connected**: Wi-Fi, virtual Bluetooth, the web page and updates all work
- **See inside**: live pin levels and the serial log
- **Original firmware too**: version 4.8.5, from your own backup

```sh
tools/dev.sh qemu && tools/dev.sh fw && tools/dev.sh image && tools/dev.sh sim   # then open http://127.0.0.1:8080
```

Needs Linux with Docker and Node 18+. [How it works](docs/emulator.md)

## Learn more

- [Features](docs/firmware.md): everything it does and how to use it
- [Install](docs/install.md): in the browser or with a Linux PC, and the way back
- [Build](docs/build.md): compile it yourself
- [Emulator](docs/emulator.md): run it without the hardware
- [Hardware](docs/hardware.md): the board and how it works
- [Articles on RoboLegion](https://robolegion.com/tag/qingping-air-monitor-lite/): how it was made, from the emulator
  and the first boot loop to the release

## Credits

- [nemethhh](https://github.com/nemethhh) published the MQTT "type-23" push method, which makes it possible to
  install without opening the case, in [esphome-qingping-cgdn1](https://github.com/nemethhh/esphome-qingping-cgdn1),
  an ESPHome firmware for the same device.
- [noxend](https://github.com/noxend) published hardware notes that this project builds on, and a fix for the
  memory chip that standard ESP-IDF refuses to start with, in
  [qingping-cgdn1](https://github.com/noxend/qingping-cgdn1), another firmware for the same device.
- [catskull](https://github.com/catskull) published a pinout and a dump of the original firmware, in
  [qingping-co2-research](https://github.com/catskull/qingping-co2-research).
- [ivaschru](https://github.com/ivaschru) worked out which original firmware runs on which board, in
  [anything-to-esphome](https://github.com/ivaschru/anything-to-esphome).

[MIT licence](LICENSE), third-party parts in [NOTICE.md](NOTICE.md). Not affiliated with Qingping or Apple.
