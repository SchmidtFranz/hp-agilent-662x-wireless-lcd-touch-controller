# Wireless Touchscreen Controller for HP/Agilent 662xA Power Supplies

A wireless, battery-powered 7-inch benchtop touch controller for **HP/Agilent 662xA** multi-channel GPIB system DC power supplies (tested on an **HP 6624A**, with built-in presets for the entire **6621A–6629A** series plus a **Custom 1–4 channel** configuration).

The system pairs a portable **Waveshare ESP32-S3-Touch-LCD-7B** touchscreen controller on the bench over **ESP-NOW** with an **ESP32-WROOM-32** bridge connected to an **AR488** GPIB adapter at the rear of the power supply.

![Touchscreen UI Preview (Demo Mode — 2 Channels ON, 2 OFF)](docs/images/ui_preview.png)

---

## Key Features

- **Portable 7" 1024×600 Capacitive Touchscreen UI (LVGL 9):**
  - Dark bench-instrument theme with color-coded channel cards (`CH1`–`CH4`), `CV`/`CC`/`OVP`/`OCP`/`OFF` badges, and per-channel + total power (`W`).
  - **Fixed-slot tabular readouts** (`V`, `A`, `W`) — every digit and unit occupies a dedicated fixed position so values never shift horizontally.
  - **Left-side fold-out menu (`≡`)** with an **OCP / OVP Protection Limits** page (per-channel OVP voltage trip + OCP enable toggle) and a **PSU Model** selector (presets for all HP/Agilent **6621A–6629A** models plus **Custom** 1–4 outputs).
  - **Persistent NVS storage** for PSU model, custom limits, GPIB address (`1–30`), last set voltages/currents, and OVP/OCP limits (all outputs always boot safely **OFF**).
  - **20%–100% backlight control** (20% steps) and calibrated **1S Li-Ion/LiPo battery voltage + % gauge**.
- **Fast HP-IB Command & Polling Engine:**
  - **HP-IB semicolon (`;`) command chaining** (`OUT 1,0;OUT 2,0;OUT 3,0;OUT 4,0` cuts all outputs in one GPIB message), instant command preemption, and active-channel priority polling.
  - Works with any **AR488** serial GPIB adapter (includes a small `++auto 2` patch for HP-IB queries like `VOUT? 1`).
- **Safety-First Wireless Link (ESP-NOW):**
  - Peer MAC whitelisting + application-layer **CRC-16/CCITT** on every packet.
  - **Autonomous 3.0 s heartbeat failsafe watchdog** on the PSU bridge automatically shuts all outputs OFF if the wireless link drops (toggleable from the UI).
  - **Closed-loop readback verification**, sequence-ID deduplication, and **Safe Boot** (`OUT 1..4,0`).
  - **Dynamic GPIB address (`1–30`):** Configured on the touchscreen and synced to the bridge automatically in every heartbeat.

---

## System Architecture

```mermaid
flowchart LR
    subgraph Bench["Benchtop Controller (Portable / 1S Li-Ion)"]
        LCD["Waveshare ESP32-S3-Touch-LCD-7B\n(lcd_controller)\n1024x600 LVGL 9 + GT911"]
    end

    subgraph Rear["PSU Rear Panel"]
        ESP["ESP32-WROOM-32\n(psu_bridge)\nESP-NOW + Safety Watchdog\nHP-IB Command Engine"]
        GPIB["AR488 GPIB Interface\n(Hardware-flexible — see\nTwilight-Logic/AR488)"]
        PSU["HP/Agilent 662xA\nGPIB Address 1-30"]
    end

    LCD <== "ESP-NOW (Ch 6)\nCRC-16 + 500ms Heartbeat" ==> ESP
    ESP <== "UART (19200 8N1)" ==> GPIB
    GPIB <== "IEEE-488 / GPIB" ==> PSU
```

---

## Hardware Overview

- **Benchtop Controller:** **Waveshare ESP32-S3-Touch-LCD-7B** (7" 1024×600 RGB LCD, GT911 capacitive touch, CH32V003 IO extension, optional 1S 18650 Li-Ion battery).
- **Wireless Bridge:** **ESP32-WROOM-32** (`psu_bridge`, UART2 on `GPIO 17` TX / `GPIO 16` RX at `19200` baud).
- **GPIB Interface (Variable):** Any serial **AR488** GPIB adapter works. Check the upstream **[Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488)** repository and manual for all supported boards, pin layouts, SN7516x transceiver options, and adapter PCBs. *(My personal build in `ar488/` uses an Arduino Nano + MAX14931EASE+ isolator simply because those were the parts I had on hand; see [docs/HARDWARE_WIRING.md](docs/HARDWARE_WIRING.md) for that example wiring.)*

---

## Repository Structure

```text
.
├── README.md                      # Project overview and build/flash guide
├── LICENSE                        # MIT License (original firmware & docs)
├── THIRD_PARTY_LICENSES.md        # Third-party libraries & GPLv3 attribution
├── docs/
│   ├── images/ui_preview.png      # 1024x600 UI preview (2 ON / 2 OFF demo mode)
│   ├── HARDWARE_WIRING.md         # Waveshare 7B hardware config + example GPIB wiring
│   ├── PROTOCOL_AND_SAFETY.md     # ESP-NOW binary protocol, CRC-16, failsafe, HP-IB engine
│   └── UI_AND_OPERATION.md        # Touchscreen UI guide, 662xA presets, Custom PSU config, NVS
├── enclosure/                     # Reserved for 3D printable case/enclosure STEP/STL files
├── shared/
│   └── psu_protocol.h             # Shared packed ESP-NOW packet structs, CRC-16, peer MACs
├── lcd_controller/                # ESP-IDF v6.1.1 firmware for Waveshare ESP32-S3-Touch-LCD-7B
│   └── main/                      # board_7b, psu_state, espnow_link, ui_psu, main
├── psu_bridge/                    # ESP-IDF v6.1.1 firmware for PSU-side ESP32-WROOM-32
│   └── main/                      # ar488_6624a, main
└── ar488/                         # Example AR488 v0.53.46 firmware for Arduino Nano (GPLv3)
    ├── COPYING
    └── src/AR488/                 # Includes the 1-line ++auto 2 query patch for HP-IB
```

---

## Detailed Documentation

- **[Hardware & Wiring Guide](docs/HARDWARE_WIRING.md)** — Waveshare 7B hardware configuration and example UART/GPIB bridge wiring.
- **[Wireless Protocol & Safety Architecture](docs/PROTOCOL_AND_SAFETY.md)** — ESP-NOW packet specification, CRC-16/CCITT, autonomous failsafe watchdog, HP-IB chaining, and active-channel polling.
- **[Touchscreen UI & Operation Guide](docs/UI_AND_OPERATION.md)** — Full 662xA model table, Custom 1–4 channel configuration, NVS persistence behavior, and operating notes.

---

## Build & Flash Instructions

### Prerequisites

- **ESP-IDF v6.1.1** (for `lcd_controller` and `psu_bridge`)
- **Arduino CLI** or Arduino IDE (for your chosen AR488 board)

### 1. Configure Peer MAC Addresses

Edit `shared/psu_protocol.h` to match the Wi-Fi STA MAC addresses of your two ESP32 boards (printed on serial boot):

```c
#define PSU_LCD_MAC_INIT    { 0x80, 0xB5, 0x4E, 0xCA, 0x56, 0x6C }
#define PSU_BRIDGE_MAC_INIT { 0x08, 0x3A, 0xF2, 0x51, 0x14, 0xD0 }
```

### 2. Flash Your AR488 GPIB Adapter

Configure [Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488) for your chosen board/pinout at `19200` baud (or use the included Arduino Nano build in `ar488/src/AR488`). Apply the 1-line `isQuery` patch (`memchr(buffr, '?', dsize) != NULL` in `AR488.ino`) so `++auto 2` works on HP-IB queries like `VOUT? 1`.

```powershell
# Example for the included Arduino Nano build:
arduino-cli compile --fqbn arduino:avr:nano ar488/src/AR488
arduino-cli upload -p COM12 --fqbn arduino:avr:nano ar488/src/AR488
```

### 3. Build & Flash Remote PSU Bridge (`psu_bridge`)

```powershell
cd psu_bridge
idf.py set-target esp32
idf.py build
idf.py -p COM7 flash
```

### 4. Build & Flash Touchscreen Controller (`lcd_controller`)

```powershell
cd lcd_controller
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash
```

---

## Credits & Licensing

- **Original firmware & documentation** (`lcd_controller/`, `psu_bridge/`, `shared/`, `docs/`, `README.md`) are licensed under the **[MIT License](LICENSE)** (`Copyright (c) 2026 Schmidt Franz` — attribution/copyright notice required). None of these directories include, copy, or link against GPLv3 code.
- **LCD & ESP-IDF libraries** (auto-fetched via ESP-IDF Component Manager, not vendored in git):
  - **LVGL** (`v9.6.1`, MIT License; bundled Montserrat fonts under SIL OFL 1.1) — UI graphics engine
  - **Espressif `esp_lvgl_port`** (`v2.9.3`, Apache-2.0) — LVGL ↔ ESP-IDF display/touch bridge
  - **Espressif `esp_lcd_touch` / `esp_lcd_touch_gt911`** (`v1.2.1` / `v1.2.2`, Apache-2.0) — GT911 capacitive touch driver
  - **Espressif ESP-IDF** (`v6.1.1`, Apache-2.0) — RGB LCD, I²C, ESP-NOW, UART, NVS
- **AR488 GPIB firmware** (`ar488/`) is a separate standalone firmware binary based on [Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488) (`v0.53.46`, by John Chajecki, inspired by Emanuele Girlando; includes Rob Tillaart's `DEVNULL` v0.1.5 under MIT) under the **GNU General Public License v3.0** (see [`ar488/COPYING`](ar488/COPYING)).
- See **[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)** for the full dependency and license breakdown.
