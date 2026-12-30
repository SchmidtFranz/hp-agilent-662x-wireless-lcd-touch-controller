/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_lvgl_port.h"

#include "board_7b.h"
#include "psu_state.h"
#include "ui_psu.h"
#include "espnow_link.h"

static const char *TAG = "hp6624a_lcd";

void app_main(void)
{
    /* Initialize NVS (needed later for Wi-Fi / ESP-NOW & saved presets) */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "Starting HP 6624A Wireless Touch Controller (Waveshare 7B)");

    board_7b_handles_t board;
    ESP_ERROR_CHECK(board_7b_init(&board));

    /* Initialize LVGL port task */
    const lvgl_port_cfg_t lvgl_cfg = {
        .task_priority = 4,
        .task_stack = 8192,
        .task_affinity = 1,
        .task_max_sleep_ms = 500,
        .timer_period_ms = 5,
    };
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    /* Register 1024x600 RGB LCD with LVGL using a fast internal-SRAM draw buffer
     * so LVGL renders in SRAM and only flushes small dirty rects to PSRAM */
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = NULL,
        .panel_handle = board.panel,
        .buffer_size = BOARD_LCD_H_RES * 40,
        .double_buffer = false,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = false,
            .mirror_x = false,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma = true,
            .buff_spiram = false,
            .full_refresh = false,
            .direct_mode = false,
        },
    };
    const lvgl_port_display_rgb_cfg_t rgb_cfg = {
        .flags = {
            .bb_mode = true,
            .avoid_tearing = false,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp_rgb(&disp_cfg, &rgb_cfg);
    assert(disp != NULL);

    /* Register GT911 touch input if available */
    if (board.touch != NULL) {
        const lvgl_port_touch_cfg_t touch_cfg = {
            .disp = disp,
            .handle = board.touch,
        };
        lv_indev_t *indev = lvgl_port_add_touch(&touch_cfg);
        if (indev) {
            ESP_LOGI(TAG, "Touch input registered with LVGL");
        }
    }

    psu_state_init();
    psu_state_tick(board_7b_read_battery_mv());
    ESP_ERROR_CHECK(espnow_link_init());

    /* Build UI */
    if (lvgl_port_lock(0)) {
        ui_psu_create();
        psu_system_state_t snap;
        psu_state_get_snapshot(&snap);
        ui_psu_refresh(&snap);
        lvgl_port_unlock();
    }

    /* Periodic UI refresh loop (~10 Hz); sample battery every 2 seconds */
    uint32_t tick_count = 0;
    while (1) {
        uint16_t bat_mv = 0;
        if ((tick_count % 20) == 0) {
            bat_mv = board_7b_read_battery_mv();
        }
        psu_state_tick(bat_mv);

        psu_system_state_t snap;
        psu_state_get_snapshot(&snap);
        if (lvgl_port_lock(50)) {
            ui_psu_refresh(&snap);
            lvgl_port_unlock();
        }

        tick_count++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
