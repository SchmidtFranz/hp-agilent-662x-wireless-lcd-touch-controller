# Wireless Protocol, Safety & GPIB Architecture

## 1. ESP-NOW Wireless Link

The `lcd_controller` (ESP32-S3) and `psu_bridge` (ESP32-WROOM-32) communicate directly over **ESP-NOW** on fixed Wi-Fi **Channel 6** with zero router/AP dependency.

### Packet Framing & Integrity (`shared/psu_protocol.h`)

Every packet is packed (`__attribute__((packed))`) and carries:
- **Header (`psu_pkt_hdr_t`):**
  - `magic` (`0x5053` = `"PS"`)
  - `version` (`1`)
  - `msg_type` (`HEARTBEAT`, `CMD_SET`, `CMD_ALL_OFF`, `ACK`, `TELEMETRY`)
  - `session_id` (random 32-bit ID generated per LCD boot)
  - `seq_id` (monotonically increasing sequence counter)
- **Payload** (integer millivolts `mV` and milliamps `mA` — no floating-point over the air)
- **Trailer:** `uint16_t crc16` (**CRC-16/CCITT**, polynomial `0x1021`, init `0xFFFF`)

### Message Types

| Type | Direction | Rate / Trigger | Purpose |
|---|---|---|---|
| `PSU_MSG_HEARTBEAT` (`0x01`) | LCD → Bridge | Every `500 ms` | Keeps safety watchdog alive; carries `watchdog_enable` and target `gpib_addr` (`1–30`) |
| `PSU_MSG_CMD_SET` (`0x02`) | LCD → Bridge | On user edit | Sets `VSET`, `ISET`, `OVP`, `OCP`, and/or `OUT` (selected by `field_mask`) |
| `PSU_MSG_CMD_ALL_OFF` (`0x03`) | LCD → Bridge | On `ALL OFF` tap | Priority emergency shutdown of all 4 outputs |
| `PSU_MSG_ACK` (`0x04`) | Bridge → LCD | After command | Confirms execution + readback `vset_mv` / `iset_ma` for `ack_seq_id` |
| `PSU_MSG_TELEMETRY` (`0x05`) | Bridge → LCD | After each poll (~4–10 Hz) | Full 4-channel telemetry (`vout_mv`, `iout_ma`, `vset_mv`, `iset_ma`, `output_on`, `reg_mode`, `fault_flags`) |

### Non-Blocking Async TX & Coalescing (`lcd_controller/main/espnow_link.c`)

- Button presses enqueue commands onto a Core 0 FreeRTOS worker task (`cmd_tx_task`) and return in **0 ms**, keeping the LVGL UI on Core 1 completely responsive.
- Consecutive queued `CMD_SET` entries for the same channel are **coalesced** so rapid taps jump directly to the latest setpoint.
- `CMD_ALL_OFF` clears the TX queue and jumps straight to the front.
- Unacknowledged commands retry up to 3× (`320 ms` ACK window); `psu_bridge` deduplicates retried `(session_id, seq_id)` pairs by resending the cached ACK without re-executing GPIB writes.

---

## 2. Safety Architecture

1. **Peer MAC Whitelisting:** Both boards reject any ESP-NOW frame whose source MAC does not match the configured peer.
2. **Application-Layer CRC-16:** Any packet failing CRC-16/CCITT is silently dropped before touching state or the watchdog timer.
3. **Autonomous Heartbeat Failsafe Watchdog (`3.0 s`):**
   - If the LCD stops sending valid heartbeats for `> 3000 ms` (e.g., dead battery, out of range, reboot), `psu_bridge` autonomously triggers `ar488_6624a_all_off()`, sets `PSU_FAULT_WATCHDOG`, and reports `FAILSAFE` once the link returns.
   - Can be toggled to `WDG: BYPASSED` from the top bar when unattended output operation is intentionally desired.
4. **Safe Boot:**
   - On startup, `psu_bridge` immediately turns all 4 HP 6624A outputs **OFF** (`OUT 1,0;OUT 2,0;OUT 3,0;OUT 4,0`).
   - On startup, `lcd_controller` restores saved setpoints from NVS with `output_on = 0` and pushes `VSET + ISET + OUT 0` on first link-up so saved voltages/currents are ready while all outputs remain safely **OFF**.
5. **Closed-Loop Readback Verification:** Every `CMD_SET` and `ALL_OFF` verifies the changed parameter(s) back from the HP 6624A via `VSET?` / `ISET?` / `OUT?`.

---

## 3. HP-IB / AR488 High-Speed Engine (`psu_bridge/main/ar488_6624a.c`)

### AR488 Configuration (`19200` baud + Patched `++auto 2`)

On boot (and whenever the GPIB address changes from the LCD), `psu_bridge` configures the Nano:

```text
++mode 1
++addr <1..30>
++auto 2
++eoi 1
++eos 2
++ifc
```

Because legacy HP 662xA queries put the channel number *after* the question mark (e.g. `VOUT? 1`, `IOUT? 2`), `ar488/src/AR488/AR488.ino` is patched so `isQuery` checks `memchr(buffr, '?', dsize) != NULL`. This allows `++auto 2` to immediately read the instrument response without sending a separate `++read eoi` command, cutting query latency in half.

### Command Chaining & Preemption

- **Simultaneous `ALL OFF`:** Sends `OUT 1,0;OUT 2,0;OUT 3,0;OUT 4,0` in a single HP-IB message (<50 ms), then verifies all 4 channels with `OUT? 1..4` (retrying individually if needed).
- **Chained Channel Writes:** Multiple fields in a single `CMD_SET` are combined into one `;`-separated message (e.g. `VSET 1,5.000;ISET 1,1.000;OUT 1,1`), followed by targeted readback of only the modified fields.
- **Instant Command Preemption:** `ar488_6624a_poll_channel()` checks `has_pending_cmd()` before every individual GPIB query and aborts polling immediately when a user command arrives.
- **Active-Channel Priority Polling:**
  - Channels that are **ON** or still discharging (`VOUT > 0.05 V` or `IOUT > 20 mA`) are polled every pass (`VOUT?` + `IOUT?`, with `STS?` every 2nd pass).
  - Channels that are **OFF** and at zero are refreshed periodically in the background (`VSET?`/`ISET?`/`OUT?` every 10th round) to pick up any front-panel edits without slowing active channels.
- **Reply Desync Protection:**
  - `uart_read_line()` ignores leading blank `\n` lines.
  - Every query flushes trailing bytes after a `10 ms` turnaround (and drains `120 ms` + flushes on timeout).
  - Out-of-range readings exceeding channel physical limits are rejected and resynced.
