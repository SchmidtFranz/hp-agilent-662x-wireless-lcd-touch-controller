/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_LCD_H_RES     1024
#define BOARD_LCD_V_RES     600

typedef struct {
    esp_lcd_panel_handle_t panel;
    esp_lcd_touch_handle_t touch;
} board_7b_handles_t;

/**
 * Initialize Waveshare ESP32-S3-Touch-LCD-7B hardware:
 * - I2C bus (SDA=8, SCL=9)
 * - CH32V003 IO extension MCU (0x24)
 * - GT911 capacitive touch controller (0x5D)
 * - 1024x600 16-bit RGB LCD panel with double PSRAM framebuffers
 */
esp_err_t board_7b_init(board_7b_handles_t *out_handles);

/**
 * Set LCD backlight brightness (0 = off, 10..100 = dim to full bright).
 */
void board_7b_set_backlight(uint8_t percent);

/**
 * Read averaged battery voltage in millivolts from the onboard CH32V003
 * IO extension ADC (0x06, 10-bit 0..1023, 3.3V ref, 3:1 divider).
 * Returns 0 if I2C read fails.
 */
uint16_t board_7b_read_battery_mv(void);

#ifdef __cplusplus
}
#endif
