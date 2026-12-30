# Wireless Touchscreen Controller for HP/Agilent 662xA Power Supplies

A wireless, battery-powered 7-inch benchtop touch controller for **HP/Agilent 662xA** multi-channel GPIB system DC power supplies (designed and verified on an **HP 6624A**, with built-in presets for the entire **6621A–6629A** series plus a **Custom 1–4 channel** configuration).

The system places a compact, galvanically isolated GPIB bridge at the rear of the power supply and connects over **ESP-NOW** to a portable **Waveshare ESP32-S3-Touch-LCD-7B** touchscreen controller on the bench.

![Touchscreen UI Preview (Demo Mode — 2 Channels ON, 2 OFF)](docs/images/ui_preview.png)

---

## Key Features

- **Portable 7" 1024×600 Capacitive Touchscreen UI (LVGL 9):**
  - Dark bench-instrument theme with color-coded channel cards (`CH1`–`CH4`), `CV`/`CC`/`OVP`/`OCP`/`OFF` badges, and per-channel + total power (`W`).
  - **Fixed-slot tabular readouts** (`V`, `A`, `W`) — every digit and unit occupies a dedicated fixed position so values never shift horizontally.
  - **Hamburger menu (`≡`)** with presets for all HP/Agilent **6621A–6629A** models plus **Custom** (1–4 outputs, per-channel Min/Max Voltage & Current).
  - **Persistent NVS storage** for PSU model, custom limits, GPIB address (`1–30`), and last set voltages/currents (all outputs always boot safely **OFF**).
  - **20%–100% backlight control** (20% steps) and calibrated **1S Li-Ion/LiPo battery voltage + % gauge**.
- **Low-Latency Galvanically Isolated GPIB Bridge:**
  - **MAX14931EASE+** digital isolator provides full galvanic isolation and 3.3 V ↔ 5 V level shifting between the ESP32 and the GPIB-connected Arduino Nano.
  - **Arduino Nano running patched AR488** (`SoftwareSerial` on `D6`/`D13` at `19200` baud, patched `++auto 2` query detection for HP-IB queries like `VOUT? 1`).
  - **HP-IB semicolon (`;`) command chaining** (`OUT 1,0;OUT 2,0;OUT 3,0;OUT 4,0` cuts all 4 outputs simultaneously in a single GPIB message), instant command preemption, and active-channel priority polling.
- **Safety-First Wireless Link (ESP-NOW):**
  - Peer MAC whitelisting + application-layer **CRC-16/CCITT** on every packet.
  - **Autonomous 3.0 s heartbeat failsafe watchdog** on the PSU bridge automatically shuts all outputs OFF if the wireless link drops (toggleable from the UI).
  - **Closed-loop readback verification** on commands, sequence-ID deduplication, and **Safe Boot** (`OUT 1..4,0`).
  - **Static bridge & Nano firmware:** GPIB address (`1–30`) is configured on the touchscreen and pushed dynamically to the bridge in every heartbeat.

---

## System Architecture

```mermaid
flowchart LR
    subgraph Bench["Benchtop Controller (Portable / 1S Li-Ion)"]
        LCD["Waveshare ESP32-S3-Touch-LCD-7B\n(lcd_controller)\n1024x600 LVGL 9 + GT911\nCH32V003 IO Ext / Bat ADC"]
    end

    subgraph Rear["PSU Rear Panel (Galvanically Isolated)"]
        ESP["ESP32-WROOM-32\n(psu_bridge)\nESP-NOW Server + Safety Watchdog\nHP-IB Command Engine"]
        ISO["MAX14931EASE+\n3.3V <-> 5V\nGalvanic Isolator"]
        NANO["Arduino Nano\n(AR488 v0.53.46)\nSoftwareSerial D6/D13 @ 19200\nPatched ++auto 2"]
        PSU["HP/Agilent 6624A\n(662xA Series)\nGPIB Address 1-30"]
    end

    LCD <== "ESP-NOW (Ch 6)\nCRC-16 + 500ms Heartbeat" ==> ESP
    ESP <== "UART2 (G17 TX / G16 RX)\n19200 8N1" ==> ISO
    ISO <== "SoftwareSerial (D6 RX / D13 TX)\n19200 8N1" ==> NANO
    NANO <== "IEEE-488 / GPIB\n24-pin Centronics" ==> PSU
```

---

## Bill of Materials

> **Note on the GPIB Interface Stage:** The `ESP32-WROOM-32 + MAX14931EASE+ + Arduino Nano` bridge documented below is just one way to build the GPIB interface — it was assembled this way simply because those parts were already on hand. Because `psu_bridge` communicates using standard AR488/Prologix serial commands, the GPIB interface stage is completely interchangeable. Check the upstream **[Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488)** repository and manual for other supported options (such as different Arduino boards, SN7516x GPIB buffer/transceiver ICs, prebuilt AR488 PCBs, or running AR488 directly on an ESP32).

| Component | Details | Role |
|---|---|---|
| **Waveshare ESP32-S3-Touch-LCD-7B** | 7" 1024×600 RGB LCD, GT911 touch, CH32V003 IO ext (`0x24`), 16 MB Flash, 8 MB PSRAM | Portable wireless touchscreen controller |
| **1S 18650 Li-Ion Cell** | 3.7 V nominal, ≥3 A discharge rating | Optional portable battery power for 7B LCD |
| **ESP32-WROOM-32 Dev Board** | ESP32-D0WDQ6, CP2102 USB-UART | PSU-side ESP-NOW bridge & HP-IB engine |
| **MAX14931EASE+** | 16-SOIC 3-fwd / 1-rev digital isolator (2.75 kVrms) | Galvanic isolation + 3.3 V ↔ 5 V UART level shifting |
| **2× Decoupling Capacitors** | 100 nF ceramic (or film) on `VDDA–GNDA` and `VDDB–GNDB` | Isolator power-rail decoupling |
| **Arduino Nano (ATmega328P)** | 5 V, 16 MHz | AR488 GPIB bit-bang interface |
| **24-Pin IEEE-488 / GPIB Connector** | Centronics male GPIB plug | Direct connection to HP 6624A rear GPIB port |
| **5 V USB Power Supply** | Dedicated 5 V supply for rear bridge | Powers ESP32 + Nano during PSU operation |

---

## Repository Structure

```text
.
├── README.md                      # Project overview and build/flash guide
├── docs/
│   ├── images/ui_preview.png      # 1024x600 UI preview (2 ON / 2 OFF demo mode)
│   ├── HARDWARE_WIRING.md         # Complete pinouts, MAX14931 isolation wiring, GPIB & 7B notes
│   ├── PROTOCOL_AND_SAFETY.md     # ESP-NOW binary protocol, CRC-16, failsafe, HP-IB optimization
│   └── UI_AND_OPERATION.md        # Touchscreen UI guide, 662xA presets, Custom PSU config, NVS
├── enclosure/                     # Reserved for 3D printable case/enclosure STEP/STL files
├── shared/
│   └── psu_protocol.h             # Shared packed ESP-NOW packet structs, CRC-16, peer MACs
├── lcd_controller/                # ESP-IDF v6.1.1 firmware for Waveshare ESP32-S3-Touch-LCD-7B
│   ├── CMakeLists.txt
│   ├── partitions.csv
│   ├── sdkconfig.defaults
│   ├── dependencies.lock
│   └── main/
│       ├── main.c                 # LVGL 9 init, GT911 touch, 10 Hz refresh loop
│       ├── board_7b.h / .c        # CH32V003 IO ext, RGB LCD timings, calibrated battery ADC
│       ├── psu_state.h / .c       # Thread-safe state, 662xA presets, Custom limits, NVS persistence
│       ├── espnow_link.h / .c     # Async non-blocking ESP-NOW TX/RX, coalescing, 500 ms heartbeat
│       └── ui_psu.h / .c          # 1024x600 UI, fixed-slot tabular digits, modals, hamburger menu
├── psu_bridge/                    # ESP-IDF v6.1.1 firmware for PSU-side ESP32-WROOM-32
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/
│       ├── main.c                 # ESP-NOW server, 3.0 s failsafe watchdog, priority command loop
│       └── ar488_6624a.h / .c     # UART2 @ 19200, ++auto 2 queries, ';' chaining, desync protection
└── ar488/                         # Configured Arduino Nano AR488 v0.53.46 firmware (GPLv3)
    ├── COPYING
    ├── README.md
    └── src/AR488/                 # AR488_NANO, SoftwareSerial D6/D13 @ 19200, patched ++auto 2
```

---

## Detailed Documentation

- **[Hardware & Wiring Guide](docs/HARDWARE_WIRING.md)** — MAX14931EASE+ pin-by-pin schematic, Arduino Nano GPIB pinout, Waveshare 7B hardware details, and power/isolation guidance.
- **[Wireless Protocol & Safety Architecture](docs/PROTOCOL_AND_SAFETY.md)** — ESP-NOW packet specification, CRC-16/CCITT, autonomous failsafe watchdog, HP-IB command chaining, and active-channel polling.
- **[Touchscreen UI & Operation Guide](docs/UI_AND_OPERATION.md)** — Full 662xA model table, Custom 1–4 channel configuration, NVS persistence behavior, and operating notes.

---

## Build & Flash Instructions

### Prerequisites

- **ESP-IDF v6.1.1** (used for both `lcd_controller` and `psu_bridge`)
- **Arduino CLI** (or Arduino IDE) with `arduino:avr` core (`arduino:avr:nano`)

### 1. Configure Peer MAC Addresses

Edit `shared/psu_protocol.h` to match the Wi-Fi STA MAC addresses of your two ESP32 boards (printed on serial boot):

```c
#define PSU_LCD_MAC_INIT    { 0x80, 0xB5, 0x4E, 0xCA, 0x56, 0x6C }
#define PSU_BRIDGE_MAC_INIT { 0x08, 0x3A, 0xF2, 0x51, 0x14, 0xD0 }
```

### 2. Flash Arduino Nano (AR488)

```powershell
arduino-cli compile --fqbn arduino:avr:nano ar488/src/AR488
arduino-cli upload -p COM12 --fqbn arduino:avr:nano ar488/src/AR488
```

Key AR488 customizations already applied in `ar488/src/AR488/`:
- `#define AR488_NANO`
- `#define AR_SERIAL_SWPORT` on `SW_SERIAL_RX_PIN 6` (`D6`) and `SW_SERIAL_TX_PIN 13` (`D13`) at `19200` baud
- `LED_BUILTIN` (`D13`) initialization guarded so `SoftwareSerial` TX stays idle HIGH
- `isQuery` check updated to `memchr(buffr, '?', dsize) != NULL` so `++auto 2` auto-reads HP-IB queries such as `VOUT? 1`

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
- **Arduino Nano GPIB firmware** (`ar488/`) is a separate standalone firmware binary (communicating with `psu_bridge` strictly over an isolated UART serial link) based on [Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488) (`v0.53.46`, by John Chajecki, inspired by Emanuele Girlando; includes Rob Tillaart's `DEVNULL` v0.1.5 under MIT) and remains licensed under the **GNU General Public License v3.0** (see [`ar488/COPYING`](ar488/COPYING)).
- See **[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)** for the full dependency and license breakdown.
