# Hardware

[Board](#board) · [Parts](#parts) · [Pins](#pins) · [Programming pads](#programming-pads) · [Flash](#flash) · [Package ID 3](#package-id-3)

## Board

| | |
|---|---|
| **Supported** | the board without an extra STM32 chip, such as `DANY_PB_MB_P3_ESP32_20220530` |
| **Not supported** | the older board with an STM32, such as `DANY_PB_MB_D5_20200929` |

To tell them apart without opening the case: [by firmware version](install.md#is-my-monitor-supported).

The name is printed on the board. USB-C is for power only.

## Parts

| Part | Chip | Connection |
|---|---|---|
| Processor | ESP32-WROVER-B, 4 MB flash, 8 MB PSRAM (4 MB usable directly) | |
| Screen | 160 × 128 OLED, black and white on our unit | SPI |
| CO₂ | SCD40 | I2C0, `0x62` |
| Temperature, humidity | SHT4x | I2C0, `0x44` |
| Dust | PMSA003I, with a fan | I2C0, `0x12` |
| Apple HomeKit | MFi authentication chip | I2C0, `0x10` |
| Touch strip | ATtiny814 | I2C1, `0x0C` |

## Pins

| GPIO | Function |
|---|---|
| 23 | power latch: high keeps the monitor on when on battery |
| 18 | charging: high = on, low = off |
| 13 | dust sensor and fan power. **Keep it high:** when low, CO₂ readings stop too |
| 36 | back button, low when pressed |
| 34 | USB connected, low |
| 35 | charging now, low |
| 39 | battery voltage, through a 1:2 divider |
| 25 / 21 / 19 | status light: red / green / blue |
| 26 / 27 | I2C0 SDA / SCL, 20 kHz |
| 12 / 14 | I2C1 SDA / SCL, 400 kHz |
| 32 | touch data ready, low |
| 4 / 5 / 15 / 2 / 22 | screen MOSI / SCLK / CS / DC / RST. Hold CS low |

## Programming pads

Only needed if you open the case.

| Pad | Signal | Programmer |
|---|---|---|
| TP22 or TP7 | 3.3 V | 3V3 |
| TP32 | ground | GND |
| TP23 | ESP32 TX | RX |
| TP31 | ESP32 RX | TX |
| TP33 | EN, restarts the chip | RTS |
| pin 25 of the ESP32 module | GPIO0, low = flashing mode | DTR |

## Flash

This firmware keeps the original bootloader and partition table.

| Partition | Offset | Size | Used for |
|---|---|---|---|
| nvs | 0x9000 | 16 KB | settings and HomeKit pairing |
| otadata | 0xD000 | 8 KB | which slot starts |
| phy_init | 0xF000 | 4 KB | original firmware's radio data |
| miio_fw1 | 0x10000 | 1920 KB | firmware slot 1 |
| miio_fw2 | 0x1F0000 | 1920 KB | firmware slot 2 |
| test | 0x3D0000 | 140 KB | original settings, factory record, our history |
| factory_nvs | 0x3F3000 | 16 KB | HomeKit setup code |
| nvs_keys | 0x3F7000 | 4 KB | empty |
| minvs | 0x3F8000 | 16 KB | empty on our unit |

> ⚠️ Never write to anything from `0x3F3000` up, or to the factory record at `0x3D2000`. They belong to your
> monitor and can't be downloaded again.

## Package ID 3

**The trap:** this ESP32 reports package ID 3, a number Espressif never assigned. Standard ESP-IDF doesn't know
it and stops while starting the PSRAM, so the monitor restarts about every 0.4 seconds.

**The fix:** this project uses a patched copy of ESP-IDF 5.5.7's PSRAM code
([`firmware/components/esp_psram`](../firmware/components/esp_psram/README.md)). The emulator reports the same ID, so
it catches the problem before you flash.

---

Research notes: [how the original firmware uses the board](hardware-details.md) ·
[its temperature, humidity and battery formulas](stock-compensation.md)
