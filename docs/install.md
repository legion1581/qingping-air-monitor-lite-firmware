# Installing

No need to open the case. The easy way is your browser:

<a href="https://qingping-aqm-lite.robolegion.com/"><img src="../assets/install-button.svg" width="330" alt="Install from your browser"></a>

The page checks your monitor, saves a backup, and installs the latest release. There is also a way with a Linux PC:

| | [Web installer](https://qingping-aqm-lite.robolegion.com/) | Linux PC (this page) |
|---|---|---|
| **Needs** | Chrome or Edge with Bluetooth, on Windows, Mac, Android or ChromeOS | Docker and Bluetooth |
| **Backup** | before the install | before the install |
| **Checks the board** | yes | no, check it yourself |
| **Trial run first** | no | yes |
| **Status** | experimental | the original way |

## Is my monitor supported?

See the firmware version on the monitor, under **Settings → About**, before you start:

| Original firmware | Board | Supported |
|---|---|---|
| 4.8.5, 4.5.8, 4.3.4 | ESP32 | **yes** |
| 4.2.1 | ESP32 + extra microcontroller | **no** |
| any other | unknown | no |

Our own monitor came with 4.8.5. The boards of the other versions come from [ivaschru's table](https://github.com/ivaschru/anything-to-esphome#readme).
Both boards report hardware version `0001`, so that number doesn't help.

## Good to know about the web installer

- **Chrome asks to access your local network:** choose **Allow**. The backup comes straight from your monitor, over your
  own Wi-Fi, and never passes through the internet.
- **Keep `cgdn1-backup.zip` private.** It holds the full flash and the eFuses: your monitor's keys and your Wi-Fi password.
- **Apple Home:** holding the touch strip can reset the pairing. If the monitor stops answering there, remove it and add it again.
- **To cancel during the backup:** while the screen says **Backup**, hold the touch strip for 7 seconds. The monitor
  returns to the original firmware. It also does that by itself after a crash or a power cut, after 2 minutes
  without Wi-Fi, and after 15 minutes without a download.
- **At the end** the page shows a button to the monitor's web dashboard.

The web installer checks the board for you. Then its backup tool checks the board itself: the chip, the flash layout, and
that the sensors and the touch strip answer the ESP32 directly. If anything is different, it installs nothing.

During the web install, the monitor sends its readings, hardware address and Wi-Fi name to the installer's
server, which doesn't keep these messages. The password never goes there. The site counts installs
anonymously: the step reached, firmware versions, chip revision and browser type. No addresses, names or IDs of the monitor. [How it is hosted](../web-flasher/server/README.md)

# With a Linux PC

You need:

- a Linux PC with **Docker** and **Bluetooth**, on the same 2.4 GHz network as the monitor
- the monitor on **USB power**

> ⚠️ Only for the board **without** the extra microcontroller: [is my monitor supported?](#is-my-monitor-supported)

```sh
git clone https://github.com/legion1581/qingping-air-monitor-lite-firmware
cd qingping-air-monitor-lite-firmware
pip install bleak
```

In the commands below, `PC_IP` is your PC's address, such as `192.168.1.10`.

## 1. Back up

This is your only way back to the original firmware, so don't skip it.

**Build the backup tool** with your Wi-Fi name and password:

```sh
READER_SSID='...' READER_PASS='...' READER_HOST=PC_IP tools/dev.sh reader
```

**Terminal 1**, receives the backup:

```sh
python3 tools/dump_receiver.py --out cgdn1-backup.bin
```

**Terminal 2**, sends the tool to the monitor:

```sh
python3 tools/sim_mqtt_ota.py --image ~/.cache/qingping_cgdn1/reader-real.ota.bin \
    --host 0.0.0.0 --url-host PC_IP --down qingping/cgdn1/down --up qingping/cgdn1/up --push-after 30
```

**On the monitor**, hold one end of the touch strip until three dots appear (7 to 9 seconds), let go, and wait for the
large Wi-Fi icon. This unlinks Qingping's app.

<img src="../web-flasher/hold-strip.gif" width="320" alt="Hold one end of the strip until three dots appear, let go, then wait for the large Wi-Fi icon">


**Terminal 3**, connects the monitor to your PC:

```sh
python3 tools/sim_ble_provision.py --adapter hci0 --wifi-ssid '...' --wifi-password '...' \
    --mqtt-host PC_IP --mqtt-read qingping/cgdn1/down --mqtt-write qingping/cgdn1/up
```

Wait a few minutes. You get `cgdn1-backup.bin` and `cgdn1-backup-efuse.bin`, and the monitor returns to the
original firmware. **Keep both files private:** they hold your monitor's keys.

## 2. Try it (optional)

Runs the firmware for 10 minutes, then goes back to the original by itself.

```sh
PROBE=real tools/dev.sh fw
python3 tools/probe_log.py --log probe.log      # in another terminal: shows the log
python3 tools/sim_mqtt_ota.py --image ~/.cache/qingping_cgdn1/cgdn1-probe.ota.bin \
    --host 0.0.0.0 --url-host PC_IP --down qingping/cgdn1/down --up qingping/cgdn1/up --push-after 30
```

Restart the monitor to start the download. Keep the last command running until the original firmware is back.

## 3. Install

1. Download `cgdn1-<version>.ota.bin` from the [releases](https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases).
2. Restart the monitor.
3. Send it:

```sh
python3 tools/sim_mqtt_ota.py --image cgdn1-<version>.ota.bin \
    --host 0.0.0.0 --url-host PC_IP --down qingping/cgdn1/down --up qingping/cgdn1/up --push-after 30
```

**Stuck at 99 %?** Restart the monitor and send it again. Nothing is lost.

**Not on Wi-Fi afterwards?** On the monitor: Settings → Network → Join network.

## Updating

On the monitor's web page: **Status → Software Update**. Or from a PC:

```sh
python3 tools/ota_push.py airmonitor-xxxx.local cgdn1-<version>.bin
```

## Going back to the original firmware

```sh
# from the web installer: unzip cgdn1-backup.zip first
dd if=cgdn1-backup.bin of=stock-slot.bin bs=4096 skip=16 count=480
python3 tools/ota_push.py airmonitor-xxxx.local stock-slot.bin --force --no-wait
```

The second command must print `image: miio_app`. If it shows another name, press Ctrl+C and repeat both with `skip=496`.

---

Which file is which, how the backup works, and flashing with the case open: [install-details.md](install-details.md).
