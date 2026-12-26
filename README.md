# Open firmware for the Qingping Air Monitor Lite (CGDN1)

![Air Monitor Lite (CGDN1) open firmware](assets/hero.png)

[![Latest release](https://img.shields.io/github/v/release/legion1581/qingping-cgdn1?style=flat-square&label=release&color=2ea44f)](https://github.com/legion1581/qingping-cgdn1/releases/latest)
[![ESP32-WROVER-B](https://img.shields.io/badge/ESP32--WROVER--B-E7352C?style=flat-square&logo=espressif&logoColor=white)](docs/hardware.md)
[![ESP-IDF 5.5.7](https://img.shields.io/badge/ESP--IDF-5.5.7-E7352C?style=flat-square&logo=espressif&logoColor=white)](docs/build.md)
[![MIT licence](https://img.shields.io/badge/licence-MIT-blue?style=flat-square)](LICENSE)
<br>
[![Apple HomeKit](https://img.shields.io/badge/Apple-HomeKit-F89821?style=flat-square&logo=homekit&logoColor=white)](docs/firmware.md#homekit)
[![Home Assistant](https://img.shields.io/badge/Home-Assistant-18BCF2?style=flat-square&logo=homeassistant&logoColor=white)](docs/firmware.md#home-assistant)
[![MQTT discovery](https://img.shields.io/badge/MQTT-discovery-660066?style=flat-square&logo=mqtt&logoColor=white)](docs/firmware.md#home-assistant)
[![Bluetooth proxy](https://img.shields.io/badge/Bluetooth-proxy-0082FC?style=flat-square&logo=bluetooth&logoColor=white)](docs/firmware.md#home-assistant)
[![No cloud](https://img.shields.io/badge/cloud-not_needed-555?style=flat-square)](docs/firmware.md)

Replaces the original firmware of the air monitor. Everything runs on your own network: no cloud,
no account, no app.

- 🏠 **Apple Home**: certified HomeKit pairing
- 🔌 **Home Assistant**: MQTT, and a Bluetooth proxy for the devices nearby
- 🌐 **Web page**: live readings, 30 days of history, every setting
- 📟 **New screen**: tiles, a page per reading, weather, graphs, and five games
- ⬆️ **Easy updates**: one tap, straight from this repository

<table><tr>
<td width="57%"><img src="assets/demo.gif" alt="On the device: start-up logo, turning tiles, a page per reading, settings, typing a Wi-Fi password, five games and an update"></td>
<td width="43%"><img src="assets/web-tour.gif" alt="The web page: live readings, history graphs, settings, status and dark mode"></td>
</tr><tr>
<td align="center"><b>On the device</b></td><td align="center"><b>The web page</b></td>
</tr></table>

## Get started

| You have | Do this |
|---|---|
| The original firmware | [Install over Wi-Fi](docs/install.md), without opening the case (needs a Linux PC) |
| This firmware already | On its web page: **Status → Software Update** |
| No device | [Try it in the emulator](docs/emulator.md) on your PC |

## Learn more

- [Features](docs/firmware.md): everything it does and how to use it
- [Install](docs/install.md): backup, trial run, install
- [Build](docs/build.md): compile it yourself
- [Emulator](docs/emulator.md): run it without the hardware
- [Hardware](docs/hardware.md): the board and how it works

[MIT licence](LICENSE), third-party parts in [NOTICE.md](NOTICE.md). Not affiliated with Qingping or Apple.
