# Third-Party Libraries & Licenses

## License Scope

- **Original code & documentation** in `lcd_controller/`, `psu_bridge/`, `shared/`, `docs/`, and `README.md` are licensed under the **MIT License** (see [`LICENSE`](LICENSE)). None of these directories copy, include, or link against GPLv3 code from `ar488/`.
- **Standalone Arduino Nano GPIB firmware** in `ar488/` is a separate binary flashed onto a separate microcontroller (communicating solely over UART) and remains licensed under the **GNU General Public License v3.0 (GPLv3)** (see [`ar488/COPYING`](ar488/COPYING)).

The project uses or includes the following open-source libraries and firmware components, each governed by its own license:

---

## 1. Touchscreen Controller (`lcd_controller`) — Fetched via ESP-IDF Component Manager

Declared in [`lcd_controller/main/idf_component.yml`](lcd_controller/main/idf_component.yml) and pinned in [`lcd_controller/dependencies.lock`](lcd_controller/dependencies.lock):

| Component | Version | License | Upstream | Role |
|---|---|---|---|---|
| **LVGL (`lvgl/lvgl`)** | `9.6.1` | **MIT License** | https://github.com/lvgl/lvgl | UI graphics engine and widgets |
| **Montserrat Font** *(bundled in LVGL)* | — | **SIL Open Font License 1.1 (OFL-1.1)** | https://github.com/JulietaUla/Montserrat | Built-in `lv_font_montserrat_*` UI fonts by Julieta Ulanovsky et al. |
| **Espressif `esp_lvgl_port`** | `2.9.3` | **Apache License 2.0** | https://components.espressif.com/components/espressif/esp_lvgl_port | LVGL display/touch port & FreeRTOS task integration |
| **Espressif `esp_lcd_touch`** | `1.2.1` | **Apache License 2.0** | https://components.espressif.com/components/espressif/esp_lcd_touch | ESP-IDF touch controller abstraction |
| **Espressif `esp_lcd_touch_gt911`** | `1.2.2` | **Apache License 2.0** | https://components.espressif.com/components/espressif/esp_lcd_touch_gt911 | GT911 capacitive touch controller driver for Waveshare 7B |
| **Espressif ESP-IDF** | `6.1.1` | **Apache License 2.0** | https://github.com/espressif/esp-idf | RGB LCD peripheral driver, I²C master, ESP-NOW, Wi-Fi, NVS, FreeRTOS |

*Note: The custom Waveshare ESP32-S3-Touch-LCD-7B board driver (`lcd_controller/main/board_7b.c`) directly drives the ESP-IDF RGB LCD peripheral, I²C master bus, CH32V003 IO extension MCU (`0x24`), and GT911 touch driver without any proprietary board SDK.*

---

## 2. PSU Bridge (`psu_bridge`)

| Component | Version | License | Upstream | Role |
|---|---|---|---|---|
| **Espressif ESP-IDF** | `6.1.1` | **Apache License 2.0** | https://github.com/espressif/esp-idf | ESP-NOW, Wi-Fi, UART2, GPIO, NVS, FreeRTOS |

---

## 3. Arduino Nano GPIB Firmware (`ar488/`) — Standalone MCU Firmware

| Component | Version | License | Upstream | Role |
|---|---|---|---|---|
| **AR488 GPIB Controller** *(by John Chajecki, inspired by Emanuele Girlando)* | `0.53.46` | **GNU General Public License v3.0 (GPLv3)** | https://github.com/Twilight-Logic/AR488 | Bit-banged IEEE-488/GPIB controller on Arduino Nano |
| **DEVNULL** *(vendored inside `AR488_ComPorts.h/.cpp`)* | `0.1.5` | **MIT License** | https://github.com/RobTillaart/DEVNULL | Null `Stream` helper by Rob Tillaart (bundled by upstream AR488) |
| **Arduino AVR Core (`SoftwareSerial`, `EEPROM`)** | `1.8.6` | **GNU LGPL v2.1+** | https://github.com/arduino/ArduinoCore-avr | Arduino Nano runtime libraries |

### GPLv3 Notice & Summary of Modifications in `ar488/`

The full GPLv3 license text is preserved in [`ar488/COPYING`](ar488/COPYING), and the complete modified source code is included in [`ar488/src/AR488/`](ar488/src/AR488/). Because `ar488/` compiles to a separate standalone binary flashed onto a separate microcontroller (Arduino Nano) communicating with `psu_bridge` strictly over an external UART serial link, it remains cleanly separated under GPLv3.

Modifications made to upstream AR488 v0.53.46:
- **`ar488/src/AR488/AR488_Config.h`**: Selected `#define AR488_NANO`, enabled `#define AR_SERIAL_SWPORT` on `D6` (RX) / `D13` (TX) at `19200` baud.
- **`ar488/src/AR488/AR488_ComPorts.cpp`**: Fixed `SoftwareSerial` `dataPort` reference binding (`Stream& dataPort = swDataPort`) and ensured `SW_SERIAL_TX_PIN` initializes idle HIGH.
- **`ar488/src/AR488/AR488.ino`**: Guarded `LED_BUILTIN` (`D13`) init when `D13` is used as `SoftwareSerial` TX; updated `isQuery` detection to `memchr(buffr, '?', dsize) != NULL` so `++auto 2` automatically reads legacy HP-IB queries containing channel parameters (e.g. `VOUT? 1`).
