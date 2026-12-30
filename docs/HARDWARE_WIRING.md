# Hardware & Wiring Guide

This document describes the complete hardware interconnections for the wireless HP/Agilent 662xA controller system.

> **Flexible GPIB Interface Options:** The `ESP32-WROOM-32 + MAX14931EASE+ + Arduino Nano` combination below was chosen simply because those parts were already on hand. The GPIB interface stage is completely variable — any AR488/Prologix-compatible serial GPIB interface can be used instead. See the upstream **[Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488)** repository for all supported microcontroller boards, pin layouts, SN7516x bus transceiver circuits, and prebuilt adapter options.

---

## 1. ESP32-WROOM-32 ↔ MAX14931EASE+ ↔ Arduino Nano

The **MAX14931EASE+** (16-pin SOIC, 3 forward / 1 reverse channel digital isolator) provides both **2.75 kVrms galvanic isolation** and **3.3 V ↔ 5 V logic level translation** between the ESP32-WROOM-32 and the 5 V Arduino Nano.

The Arduino Nano communicates with the isolator over **`SoftwareSerial` on `D6` (RX) and `D13` (TX)** at `19200` baud, keeping hardware USB (`RX0`/`TX1`) completely free for flashing and avoiding any contention with the Nano's USB-UART bridge.

### Signal & Power Connections

```text
  ESP32-WROOM-32 (3.3V Side A)          MAX14931EASE+ (16-SOIC)          Arduino Nano (5V Side B)
  ===========================          =======================          ========================
                                          +---------------+
          3V3 -------------------------+--| 1  VDDA  VDDB | 16 --+------------ 5V
                                     [C1] |               |    [C2]
          GND -------------------------+--| 2  GNDA  GNDB | 15 --+------------ GND
                                          |               |
       GPIO17 (UART2 TX) -----------------| 3  INA1 OUTB1 | 14 --------------- D6  (SoftwareSerial RX)
          GND ----------------------------| 4  INA2 OUTB2 | 13  (NC)
          GND ----------------------------| 5  INA3 OUTB3 | 12  (NC)
       GPIO16 (UART2 RX) -----------------| 6  OUTA4 INB1 | 11 --------------- D13 (SoftwareSerial TX)
          3V3 ----------------------------| 7  ENA    ENB | 10 --------------- 5V
          GND ----------------------------| 8  GNDA  GNDB |  9 --------------- GND
                                          +---------------+
```

### Pin-by-Pin Table (MAX14931EASE+)

| Pin | Name | Side | Connection | Notes |
|---|---|---|---|---|
| 1 | `VDDA` | A (3.3 V) | ESP32 `3V3` | Decouple to Pin 2 with `100 nF` (`C1`) |
| 2 | `GNDA` | A (3.3 V) | ESP32 `GND` | Tie together with Pin 8 |
| 3 | `INA1` | A (3.3 V) | ESP32 `GPIO 17` (`UART2 TX`) | Forward data: ESP32 → Nano |
| 4 | `INA2` | A (3.3 V) | ESP32 `GND` | Unused input tied to defined level |
| 5 | `INA3` | A (3.3 V) | ESP32 `GND` | Unused input tied to defined level |
| 6 | `OUTA4` | A (3.3 V) | ESP32 `GPIO 16` (`UART2 RX`) | Reverse data: Nano → ESP32 |
| 7 | `ENA` | A (3.3 V) | ESP32 `3V3` | Output enable for Side A (active HIGH) |
| 8 | `GNDA` | A (3.3 V) | ESP32 `GND` | Side A ground |
| 9 | `GNDB` | B (5 V) | Nano `GND` | Side B ground |
| 10 | `ENB` | B (5 V) | Nano `5V` | Output enable for Side B (active HIGH) |
| 11 | `INB1` | B (5 V) | Nano `D13` (`SoftwareSerial TX`) | Reverse data input from Nano |
| 12 | `OUTB3` | B (5 V) | *Unconnected* | Unused output |
| 13 | `OUTB2` | B (5 V) | *Unconnected* | Unused output |
| 14 | `OUTB1` | B (5 V) | Nano `D6` (`SoftwareSerial RX`) | Forward data output to Nano |
| 15 | `GNDB` | B (5 V) | Nano `GND` | Tie together with Pin 9 |
| 16 | `VDDB` | B (5 V) | Nano `5V` | Decouple to Pin 15 with `100 nF` (`C2`) |

> **Status LED on ESP32-WROOM-32:** `GPIO 2` drives the onboard status LED:
> - **Solid ON:** Wireless link healthy and GPIB OK
> - **Slow blink:** Waiting for LCD controller
> - **Fast blink:** Failsafe tripped or GPIB communication error

> **TX Activity Indicator on Nano:** Because `D13` drives the Nano's onboard `L` LED through a 1 kΩ resistor, `L` stays lit at UART idle (HIGH) and flickers subtly during GPIB replies.

---

## 2. Arduino Nano ↔ IEEE-488 / GPIB Connector

Matches the standard `AR488_NANO` layout in `ar488/src/AR488/AR488_Layouts.h`:

| Arduino Nano Pin | GPIB Pin | Signal | Function |
|---|---|---|---|
| `A0` | `1` | `DIO1` | Data Bit 1 |
| `A1` | `2` | `DIO2` | Data Bit 2 |
| `A2` | `3` | `DIO3` | Data Bit 3 |
| `A3` | `4` | `DIO4` | Data Bit 4 |
| `A4` | `13` | `DIO5` | Data Bit 5 |
| `A5` | `14` | `DIO6` | Data Bit 6 |
| `D4` | `15` | `DIO7` | Data Bit 7 |
| `D5` | `16` | `DIO8` | Data Bit 8 |
| `D12` | `5` | `EOI` | End or Identify |
| `D11` | `6` | `DAV` | Data Valid |
| `D10` | `7` | `NRFD` | Not Ready for Data |
| `D9` | `8` | `NDAC` | Not Data Accepted |
| `D8` | `9` | `IFC` | Interface Clear |
| `D2` | `10` | `SRQ` | Service Request |
| `D7` | `11` | `ATN` | Attention |
| `D3` | `17` | `REN` | Remote Enable |
| `GND` | `12` | `SHIELD` | Cable Shield |
| `GND` | `18, 19, 20, 21, 22, 23` | `GND` | Logic Ground / Twisted-Pair Returns |

*Note: `D6` and `D13` are completely unused by `AR488_NANO` and are dedicated to `SoftwareSerial`.*

---

## 3. Waveshare ESP32-S3-Touch-LCD-7B Hardware Configuration

Implemented in `lcd_controller/main/board_7b.h` and `lcd_controller/main/board_7b.c`:

| Subsystem | Interface / Address | Configuration |
|---|---|---|
| **I²C Bus (`I2C0`)** | `SDA = GPIO 8`, `SCL = GPIO 9` | `400 kHz`, internal pull-ups enabled |
| **IO Extension MCU** | CH32V003 at I²C `0x24` | Reg `0x02` mode, `0x03` output, `0x05` PWM backlight, `0x06` 10-bit battery ADC |
| **USB / CAN Mux** | `EXIO5` = `0` | Keeps `GPIO 19/20` routed to USB-Serial/JTAG |
| **Capacitive Touch** | GT911 at I²C `0x5D` | `INT = GPIO 4`, `RST = EXIO1` |
| **RGB LCD Panel** | 16-bit RGB565 (`1024×600`) | `PCLK = 26 MHz` (`~28.4 Hz`), HSYNC `162/152/48`, VSYNC `45/13/3`, single FB + 20-line SRAM bounce buffer |
| **Backlight PWM** | CH32V003 Reg `0x05` | Active-low PWM, stepped `20%`–`100%` in `20%` increments |
| **Battery Voltage ADC** | CH32V003 Reg `0x06` | 8-sample average, 10-bit (`0..1023`), calibrated `7360 mV` full-scale (`(avg_raw * 7360 + 511) / 1023`) |

### USB Ports & Battery Power on the 7B

- **`UART1` (`Type_C1`):** Feeds the onboard CS8501 battery charger and power-path controller (use this port to charge the 1S Li-Ion battery).
- **`USB` (`Type_C2`):** Native ESP32-S3 USB-Serial/JTAG port used for flashing (`COM5`).

---

## 4. Power & Grounding Safety

- **Dedicated Rear Supply:** Power the rear ESP32 + Arduino Nano from a dedicated 5 V USB power supply during normal PSU operation.
- **Flashing Rear Boards:** When connecting a laptop to flash either the remote ESP32 or Arduino Nano, turn the HP 6624A **OFF** (or unplug the GPIB cable) so the HP 6624A's internal +5 V GPIB bus pull-ups cannot back-feed the laptop USB port.
