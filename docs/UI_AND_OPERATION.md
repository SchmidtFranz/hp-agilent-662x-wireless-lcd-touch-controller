# Touchscreen UI & Operation Guide

The **Waveshare ESP32-S3-Touch-LCD-7B** (`1024×600`) runs an LVGL 9 interface refreshed at **10 Hz** with per-digit dirty checking (only changed cells redraw).

![Touchscreen UI Preview (Demo Mode — 2 Channels ON, 2 OFF)](images/ui_preview.png)

---

## 1. Top Status Bar

From left to right:

| Element | Description |
|---|---|
| **`≡` (Menu Button)** | Opens the left-side fold-out navigation drawer (**`OCP / OVP Limits`** and **`PSU Model`**) |
| **Model Title (`6624A`)** | Displays the active PSU model (`6621A`–`6629A` or `CUSTOM`) |
| **Link Badge** | `LINK OK` (green), `GPIB ERR` (amber), `LINK LOST` / `FAILSAFE` (red), or `DEMO MODE` (amber, before bridge connects) |
| **`FAILSAFE: 3.0s`** | Tappable toggle for the autonomous 3.0 s heartbeat failsafe (`FAILSAFE: 3.0s` ↔ `WDG: BYPASSED`) |
| **`GPIB 1`** | Tappable GPIB address picker (`1–30`), saved to NVS and synced dynamically to `psu_bridge` |
| **`PWR XXX.XX W`** | Fixed-width total output power summed across all active channels |
| **`BL 100%`** | Cycles display backlight brightness in 20% steps (`20% → 40% → 60% → 80% → 100%`) |
| **Battery / USB** | Shows calibrated 1S Li-Ion `%` + voltage (`e.g. 78% 3.94V`), or `USB` when no battery is connected |
| **`ALL OFF`** | Priority red emergency shutdown button — cuts all channels simultaneously |

---

## 2. Channel Cards

Up to 4 color-coded channel cards (`CH 1` Amber, `CH 2` Cyan, `CH 3` Emerald, `CH 4` Violet) are displayed according to the active PSU model's channel count:

- **Header:** Channel number, active range subtitle (`e.g. 20V / 5A`), regulation mode badge (`CV`, `CC`, `OVP`, `OCP`, `OFF`), fixed-width channel power (`W`), and **`ON / OFF`** toggle button.
- **Live Readouts:** Large 44 pt **ACTUAL VOLTAGE (`V`)** and **ACTUAL CURRENT (`A`)** using dedicated fixed-width digit slots so proportional digits (`1` vs `8`) and 1-digit vs 2-digit values (`5.000` vs `20.000`) never shift horizontally.
- **Setpoint Buttons:** Tappable **`VSET`** and **`ISET`** buttons open the numeric keypad & step editor (`-1.0`, `-0.1`, `-0.01`, `+0.01`, `+0.1`, `+1.0`, plus `0–9`, `.`, `BS`, `CLEAR`, `CANCEL`, `APPLY`), clamped to the channel's active `[min, max]` range.
- **Expanded Touch Targets:** All interactive buttons use LVGL extended click areas (`lv_obj_set_ext_click_area`) for effortless benchtop tapping without altering button visuals.

---

## 3. Left-Side Fold-Out Menu (`≡`)

Tapping **`≡`** in the top-left corner folds out a left-side navigation drawer (tap anywhere outside to dismiss) with two pages:

### 3.1 OCP / OVP Protection Limits
- Configure per-channel **OVP (Over-Voltage Protection)** trip threshold (`1.00 V` up to channel `max + 10%`, sent via HP-IB `OVSET`).
- Toggle per-channel **OCP (Over-Current Protection)** ON/OFF (shuts the output OFF when hitting `ISET` instead of staying in CC, sent via HP-IB `OCP`).
- Displays live `OK` / `OVP TRIP` / `OCP TRIP` status per channel.
- All OVP thresholds and OCP states are saved to NVS and restored on the PSU after reboot.

### 3.2 PSU Model Selector & Custom Configuration

Tap **`≡`** in the top-left corner to select any power supply in the **HP/Agilent 662xA** family or define a **Custom** supply:

| Model | Outputs | Channel Ranges |
|---|---|---|
| **6621A** | 2 | CH1–2: `0–20 V` / `0–10 A` |
| **6622A** | 2 | CH1–2: `0–50 V` / `0–4 A` |
| **6623A** | 3 | CH1: `0–20 V / 0–10 A`, CH2: `0–50 V / 0–4 A`, CH3: `0–20 V / 0–5 A` |
| **6624A** *(default)* | 4 | CH1–2: `0–20 V / 0–5 A`, CH3–4: `0–50 V / 0–2 A` |
| **6625A** | 2 | CH1–2: `0–50 V` / `0–1 A` |
| **6626A** | 4 | CH1–4: `0–50 V` / `0–1 A` |
| **6627A** | 4 | CH1–4: `0–50 V` / `0–2 A` |
| **6628A** | 2 | CH1–2: `0–50 V` / `0–1 A` |
| **6629A** | 4 | CH1–4: `0–50 V` / `0–1 A` |
| **CUSTOM** | 1–4 | User-defined output count + per-channel `MIN V`, `MAX V`, `MIN A`, `MAX A` |

### Custom Mode

Selecting **`CUSTOM`** opens the right-hand configuration panel:
1. Choose the number of active outputs (**`1`**, **`2`**, **`3`**, or **`4`**).
2. Tap any **`MIN V`**, **`MAX V`**, **`MIN A`**, or **`MAX A`** field on each active channel row to set exact bounds with the numeric keypad.
3. Tap **`SAVE`** to persist to NVS and immediately update the main screen.

---

## 4. Persistence Across Power Cycles

All configuration is stored in ESP32-S3 NVS (`psu_cfg` namespace):
- Selected PSU model preset (`model_id`)
- Custom channel count and per-channel min/max limits (`custom_cfg`)
- Target GPIB address (`gpib_addr`)
- Last programmed voltage and current setpoints (`vset_arr`, `iset_arr`)
- Per-channel OVP trip limits and OCP enable states (`ovp_arr`, `ocp_arr`)

On every reboot, **all outputs start OFF** (`output_on = 0`), and the saved setpoints are automatically sent to the PSU with `OUT 0` as soon as the wireless link connects.
