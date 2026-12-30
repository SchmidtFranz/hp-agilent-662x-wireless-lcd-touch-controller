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

/* UART2 pins to Arduino Nano (AR488 via MAX14931EASE+ isolator, SoftwareSerial D6/D13) */
#define AR488_UART_PORT         UART_NUM_2
#define AR488_UART_TX_PIN       GPIO_NUM_17
#define AR488_UART_RX_PIN       GPIO_NUM_16
#define AR488_UART_BAUD         19200

/* HP 6624A GPIB address */
#define HP6624A_GPIB_ADDR       1

/**
 * Initialize UART2 and configure the Arduino Nano running AR488 in controller mode.
 */
esp_err_t ar488_6624a_init(uint8_t gpib_addr);

/**
 * Switch the active AR488 target GPIB address (1..30) dynamically at runtime.
 */
void ar488_6624a_set_addr(uint8_t gpib_addr);

/**
 * Immediately turn OFF all 4 channels and verify readback.
 */
esp_err_t ar488_6624a_all_off(void);

/**
 * Apply voltage/current/output/OCP settings to a channel (0..3) and verify readback.
 */
esp_err_t ar488_6624a_apply_cmd(const psu_pkt_cmd_set_t *cmd,
                                uint32_t *out_vset_mv,
                                uint32_t *out_iset_ma);

/**
 * Optional callback checked between GPIB queries so incoming commands preempt polling immediately.
 */
typedef bool (*ar488_preempt_cb_t)(void);

/**
 * Poll a single channel (0..3).
 * If full_poll is false, only fast live readings (VOUT?, IOUT?, STS?) are queried;
 * setpoints/OUT state are refreshed when full_poll is true or after commands.
 * Returns ESP_ERR_INVALID_STATE if preempted by a pending command.
 */
esp_err_t ar488_6624a_poll_channel(uint8_t ch, psu_ch_telemetry_t *out,
                                   bool poll_sts, bool full_poll,
                                   ar488_preempt_cb_t should_preempt);

#ifdef __cplusplus
}
#endif
