/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "psu_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize Wi-Fi STA + ESP-NOW peer link to the PSU-side ESP32 bridge.
 * Starts the 500 ms heartbeat & command-retry background task.
 */
esp_err_t espnow_link_init(void);

/**
 * Queue a channel setpoint/output command to the PSU bridge with CRC-16 + ACK retry.
 */
void espnow_link_send_set(uint8_t ch, uint8_t field_mask,
                          uint32_t vset_mv, uint32_t iset_ma, bool output_on);

/**
 * Queue a channel OVP voltage limit and/or OCP enable command to the PSU bridge.
 */
void espnow_link_send_prot(uint8_t ch, uint8_t field_mask,
                           uint32_t ovp_mv, bool ocp_en);

/**
 * Queue a high-priority ALL OFF command to the PSU bridge.
 */
void espnow_link_send_all_off(void);

/**
 * Update the watchdog enable flag carried inside every 500 ms heartbeat.
 */
void espnow_link_set_watchdog(bool enabled);

/**
 * Update the target GPIB address (1..30) carried inside every 500 ms heartbeat.
 */
void espnow_link_set_gpib_addr(uint8_t addr);

#ifdef __cplusplus
}
#endif
