# Open firmware for the Qingping Air Monitor Lite (CGDN1)

![Air Monitor Lite (CGDN1) open firmware](assets/hero.png)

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
