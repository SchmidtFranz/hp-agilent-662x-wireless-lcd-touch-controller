/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "psu_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PSU_LINK_DEMO = 0,      /* Local interactive simulation (no ESP-NOW peer yet) */
    PSU_LINK_CONNECTED,     /* Active ESP-NOW link with PSU bridge */
    PSU_LINK_LOST,          /* Heartbeat timeout on display side */
    PSU_LINK_FAILSAFE,      /* PSU bridge reported failsafe auto-off */
} psu_link_state_t;

typedef enum {
    PSU_MODEL_6621A = 0,
    PSU_MODEL_6622A,
    PSU_MODEL_6623A,
    PSU_MODEL_6624A,
    PSU_MODEL_6625A,
    PSU_MODEL_6626A,
    PSU_MODEL_6627A,
    PSU_MODEL_6628A,
    PSU_MODEL_6629A,
    PSU_MODEL_CUSTOM,
    PSU_MODEL_COUNT
} psu_model_id_t;

typedef struct {
    uint32_t min_mv;
    uint32_t max_mv;
    uint32_t min_ma;
    uint32_t max_ma;
} psu_ch_range_t;

typedef struct {
    uint8_t model_id;           /* psu_model_id_t */
    uint8_t num_channels;       /* 1..4 */
    psu_ch_range_t ch[PSU_NUM_CHANNELS];
} psu_profile_t;

typedef struct {
    psu_link_state_t link_state;
    bool watchdog_enabled;
    uint8_t gpib_addr;
    uint8_t fault_flags;
    uint8_t brightness_pct;
    bool battery_present;
    uint16_t battery_mv;
    uint8_t battery_pct;
    psu_profile_t profile;
    psu_profile_t custom_profile;
    psu_ch_telemetry_t ch[PSU_NUM_CHANNELS];
} psu_system_state_t;

const char *psu_model_name(uint8_t model_id);
void psu_model_get_preset(uint8_t model_id, psu_profile_t *out);

void psu_state_init(void);
void psu_state_get_snapshot(psu_system_state_t *out);

/* User control actions */
void psu_state_set_vset(uint8_t ch, uint32_t mv);
void psu_state_set_iset(uint8_t ch, uint32_t ma);
void psu_state_set_ovp(uint8_t ch, uint32_t ovp_mv);
void psu_state_set_ocp(uint8_t ch, bool ocp_en);
void psu_state_set_output(uint8_t ch, bool on);
void psu_state_toggle_output(uint8_t ch);
void psu_state_all_off(void);
void psu_state_set_watchdog(bool enabled);
void psu_state_set_gpib_addr(uint8_t addr);
void psu_state_set_brightness(uint8_t pct);
void psu_state_set_profile(uint8_t model_id, const psu_profile_t *custom_opt);

/* Incoming telemetry / link status from ESP-NOW bridge */
void psu_state_apply_telemetry(const psu_pkt_telemetry_t *tel);
void psu_state_set_link_lost(void);

/* Periodic update (advances demo simulation & updates real battery voltage in mV) */
void psu_state_tick(uint16_t battery_mv_sample);

#ifdef __cplusplus
}
#endif
