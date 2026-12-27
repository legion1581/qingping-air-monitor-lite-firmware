# Features

[Controls](#controls) · [Screen](#screen) · [Wi-Fi](#wi-fi) · [HomeKit](#homekit) · [Home Assistant](#home-assistant) · [Web page](#web-page) · [Sensors](#sensors) · [Battery](#battery) · [Updates](#updates) · [Games](#games)

<img src="../assets/demo.gif" width="480" alt="The pages, the settings menu, typing a Wi-Fi password, games and an update">

## Controls

Everything works from the touch strip.

| Touch | What it does |
|---|---|
| **Drag** | moves between pages |
| **Tap an end** | next or previous page |
| **Tap the middle** | tiles page: turns the tiles<br>Settings page: opens the menu |
| **Hold the middle** | reading page: graph of the last 24 hours or 7 days<br>other pages: opens the menu |

## Screen

**Pages:** all five readings as tiles → temperature → humidity → CO₂ → PM2.5 → PM10 → weather and clock (optional) → Settings.

- **Trend arrows** show when a reading is rising or falling.
- **Status bar** hides after 30 seconds to give the readings the full screen.
- **Pages** can turn by themselves.
- **Night mode** dims or switches off the screen and the light.
- **Number styles:** Classic, Bold, Mono, Segment, Dots.
- **Screensavers:** Bounce, Cycle, Stars, Still, Clock.

| Status light | Meaning |
|---|---|
| Level colour | how good the reading on screen is |
| Flashing red | CO₂ alert |
| Purple | Settings |
| Rainbow | installing an update |

## Wi-Fi

On the monitor: **Settings → Network**.

| Option | How |
|---|---|
| **Join network** | pick a network, then slide to a character and lift to type it |
| **Set up with phone** | scan the QR code, then enter the password on your phone |
| **WPS** | press the button on your router |

If the new network fails, the monitor goes back to the old one.

## HomeKit

- **Shows** temperature, humidity, CO₂, air quality and battery.
- **To pair:** scan the QR code under Settings → HomeKit → Show QR code, or on the web page. The code printed on the device works too.
- **Certified:** it uses the board's own Apple MFi chip, so there is no "Uncertified Accessory" warning.

## Home Assistant

- **Readings over MQTT:** enter your broker on the web page under Settings → MQTT. The sensors then appear by themselves.
- **Bluetooth proxy:** Home Assistant finds it as an ESPHome device. It forwards nearby Bluetooth devices and can connect to three at a time. It runs on USB power, and on battery if you allow it.

## Web page

Open `http://airmonitor-xxxx.local/`.

<img src="../assets/web-tour.gif" width="360" alt="The web page: readings, history graphs, settings and status">

| Tab | What's there |
|---|---|
| **Overview** | readings, history graphs, weather, HomeKit QR code |
| **Settings** | every setting, backup and restore, admin password |
| **Status** | device health, updates, restart |

Tap a reading for its history, or ⓘ for what the levels mean.

## Sensors

- **History:** 31 days of hourly average, lowest and highest values. It survives restarts.
- **Temperature** is corrected for the heat of the device itself.
- **CO₂** calibrates itself, or you can calibrate it by hand in fresh air (420 ppm).
- **PM levels** follow Chinese, US or European limits.
- **Offsets** let you fine-tune the readings.

## Battery

- The screen goes off after 10 idle minutes on battery.
- Hold the button for 2 seconds to switch off.
- The bolt icon means USB power. If the battery is low and not charging, the bolt disappears and the menu says so.

## Updates

The monitor checks for a new release once a day. To install it, open the web page: **Status → Software Update**.

An update goes to a spare slot, so a failed one never touches the version that is running.

## Games

Seven of them, under Settings → Games. [See them all, with controls](games.md)

---

For developers: [memory, storage, API and update files](build.md#inside-the-firmware).
