/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Shared binary protocol for HP/Agilent 6624A wireless controller (ESP-NOW).
 * All electrical units are integer millivolts (mV) and milliamps (mA) to avoid
 * floating-point serialization/NaN issues on the wire.
 */

#define PSU_PROTO_MAGIC             0x6624
#define PSU_PROTO_VERSION           1
#define PSU_NUM_CHANNELS            4

/* Failsafe timing defaults */
#define PSU_HEARTBEAT_INTERVAL_MS   500
#define PSU_WATCHDOG_TIMEOUT_MS     3000

/* ESP-NOW RF channel & peer MAC addresses */
#define PSU_ESPNOW_CHANNEL          6
#define PSU_LCD_MAC_INIT            { 0x80, 0xB5, 0x4E, 0xCA, 0x56, 0x6C }
#define PSU_BRIDGE_MAC_INIT         { 0x08, 0x3A, 0xF2, 0x51, 0x14, 0xD0 }

/* HP 6624A physical channel limits (40W dual-range outputs) */
typedef struct {
    uint32_t max_mv;        /* Absolute max voltage in mV */
    uint32_t max_ma;        /* Absolute max current in mA */
    uint32_t max_mw;        /* Max power in mW (40,000 mW) */
} psu_ch_limits_t;

static const psu_ch_limits_t PSU_6624A_LIMITS[PSU_NUM_CHANNELS] = {
    { 20000, 5000, 40000 }, /* CH1: 0-7V/5A or 0-20V/2A */
    { 20000, 5000, 40000 }, /* CH2: 0-7V/5A or 0-20V/2A */
    { 50000, 2000, 40000 }, /* CH3: 0-20V/2A or 0-50V/0.8A */
    { 50000, 2000, 40000 }, /* CH4: 0-20V/2A or 0-50V/0.8A */
};

typedef enum {
    PSU_MSG_HEARTBEAT = 1,
    PSU_MSG_CMD_SET   = 2,
    PSU_MSG_CMD_ALL_OFF = 3,
    PSU_MSG_ACK       = 4,
    PSU_MSG_TELEMETRY = 5,
} psu_msg_type_t;

typedef enum {
    PSU_REG_OFF = 0,
    PSU_REG_CV  = 1,
    PSU_REG_CC  = 2,
    PSU_REG_OVP = 3,
    PSU_REG_OCP = 4,
    PSU_REG_ERR = 5,
} psu_reg_mode_t;

typedef enum {
    PSU_CMD_FIELD_VSET = (1 << 0),
    PSU_CMD_FIELD_ISET = (1 << 1),
    PSU_CMD_FIELD_OUT  = (1 << 2),
    PSU_CMD_FIELD_OVP  = (1 << 3),
    PSU_CMD_FIELD_OCP  = (1 << 4),
} psu_cmd_field_mask_t;

typedef enum {
    PSU_FAULT_NONE      = 0,
    PSU_FAULT_WATCHDOG  = (1 << 0),
    PSU_FAULT_GPIB_COMM = (1 << 1),
    PSU_FAULT_BAD_RANGE = (1 << 2),
} psu_fault_flags_t;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  msg_type;
    uint32_t session_id;
    uint32_t seq_id;
} psu_pkt_hdr_t;

typedef struct __attribute__((packed)) {
    psu_pkt_hdr_t hdr;
    uint8_t  watchdog_enable;   /* 1 = auto-off on link loss (default) */
    uint8_t  gpib_addr;         /* Active GPIB address (1..30), 0 = keep current */
    uint8_t  reserved[2];
    uint16_t crc16;
} psu_pkt_heartbeat_t;

typedef struct __attribute__((packed)) {
    psu_pkt_hdr_t hdr;
    uint8_t  channel;           /* 0..3 (maps to HP 6624A ch 1..4) */
    uint8_t  field_mask;        /* bitmask of psu_cmd_field_mask_t */
    uint8_t  output_on;         /* 0 or 1 */
    uint8_t  ocp_en;            /* 0 or 1 */
    uint32_t vset_mv;
    uint32_t iset_ma;
    uint32_t ovp_mv;
    uint16_t crc16;
} psu_pkt_cmd_set_t;

typedef struct __attribute__((packed)) {
    psu_pkt_hdr_t hdr;
    uint16_t crc16;
} psu_pkt_cmd_all_off_t;

typedef struct __attribute__((packed)) {
    psu_pkt_hdr_t hdr;
    uint32_t ack_seq_id;
    uint8_t  status;            /* 0 = OK, non-zero = error */
    uint8_t  channel;
    uint16_t reserved;
    uint32_t confirmed_vset_mv;
    uint32_t confirmed_iset_ma;
    uint16_t crc16;
} psu_pkt_ack_t;

typedef struct __attribute__((packed)) {
    uint32_t vset_mv;
    uint32_t iset_ma;
    uint32_t vout_mv;
    uint32_t iout_ma;
    uint32_t ovp_mv;
    uint8_t  output_on;
    uint8_t  reg_mode;          /* psu_reg_mode_t */
    uint8_t  ocp_en;
    uint8_t  reserved;
} psu_ch_telemetry_t;

typedef struct __attribute__((packed)) {
    psu_pkt_hdr_t hdr;
    uint8_t  fault_flags;       /* psu_fault_flags_t */
    uint8_t  watchdog_active;
    uint16_t uptime_s;
    psu_ch_telemetry_t ch[PSU_NUM_CHANNELS];
    uint16_t crc16;
} psu_pkt_telemetry_t;

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
static inline uint16_t psu_crc16_ccitt(const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)bytes[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000) {
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

#ifdef __cplusplus
}
#endif
