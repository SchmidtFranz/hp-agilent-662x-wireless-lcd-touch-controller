# Hardware & Wiring Guide

## 1. Waveshare ESP32-S3-Touch-LCD-7B Configuration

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

## 2. PSU Bridge (`psu_bridge`) UART Interface

The remote **ESP32-WROOM-32** exposes a standard 3.3 V UART (`19200` baud, 8N1) to talk to any AR488 GPIB adapter:

- **`GPIO 17`:** `UART2 TX` → AR488 RX *(use level shifting / isolation if your AR488 board runs at 5 V)*
- **`GPIO 16`:** `UART2 RX` ← AR488 TX
- **`GPIO 2`:** Onboard status LED (`Solid` = linked & OK, `Slow blink` = waiting for LCD, `Fast blink` = failsafe or GPIB error)

---

## 3. GPIB Interface Options (Variable)

The GPIB interface stage is completely interchangeable — any board and wiring supported by **[Twilight-Logic/AR488](https://github.com/Twilight-Logic/AR488)** can be used (different Arduino boards, SN7516x GPIB transceiver ICs, prebuilt AR488 PCBs, etc.). Refer to the upstream AR488 repository and manual for all supported hardware layouts and GPIB connector pinouts.

### Example Build Used Here (Parts On Hand)

For reference, my personal build connects the ESP32-WROOM-32 to an **Arduino Nano** (standard `AR488_NANO` GPIB wiring) via a **MAX14931EASE+** 3.3 V ↔ 5 V digital isolator (`100 nF` decoupling caps on `VDDA–GNDA` and `VDDB–GNDB`), using `SoftwareSerial` on Nano `D6` (RX) / `D13` (TX) so Nano USB stays free:

```text
  ESP32-WROOM-32 (3.3V)            MAX14931EASE+ (16-SOIC)          Arduino Nano (5V)
  =====================            =======================          =================
       3V3 ---------------------+--| 1  VDDA   VDDB | 16 --+------- 5V
       GND ---------------------+--| 2  GNDA   GNDB | 15 --+------- GND
    GPIO17 (TX) -------------------| 3  INA1  OUTB1 | 14 ---------- D6  (SW RX)
       GND ------------------------| 4  INA2  OUTB2 | 13 (NC)
       GND ------------------------| 5  INA3  OUTB3 | 12 (NC)
    GPIO16 (RX) -------------------| 6  OUTA4  INB1 | 11 ---------- D13 (SW TX)
       3V3 ------------------------| 7  ENA     ENB | 10 ---------- 5V
       GND ------------------------| 8  GNDA   GNDB |  9 ---------- GND
```

> **Tip:** Power the rear bridge from a dedicated 5 V USB supply during PSU operation, and turn the HP 662xA OFF before connecting a laptop to flash the rear boards.
