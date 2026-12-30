/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include "board_7b.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"

static const char *TAG = "board_7b";

/* I2C bus pins (Waveshare ESP32-S3-Touch-LCD-7B) */
#define BOARD_I2C_PORT          I2C_NUM_0
#define BOARD_I2C_SDA_PIN       GPIO_NUM_8
#define BOARD_I2C_SCL_PIN       GPIO_NUM_9
#define BOARD_I2C_FREQ_HZ       400000

/* Onboard CH32V003 IO Extension MCU at 0x24 */
#define IO_EXT_ADDR             0x24
#define IO_EXT_REG_MODE         0x02
#define IO_EXT_REG_OUTPUT       0x03
#define IO_EXT_REG_INPUT        0x04
#define IO_EXT_REG_PWM          0x05
#define IO_EXT_REG_ADC          0x06

#define IO_EXT_PIN_TP_RST       1
#define IO_EXT_PIN_BL_EN        2
#define IO_EXT_PIN_LCD_RST      3
#define IO_EXT_PIN_SD_CS        4
#define IO_EXT_PIN_USB_CAN      5

/* Touch INT pin */
#define BOARD_TOUCH_INT_PIN     GPIO_NUM_4

/* RGB LCD pins (official Waveshare 7B mapping)
 * Official Waveshare porches + 26 MHz PCLK (~28.4 Hz) + 20-line SRAM bounce buffer */
#define BOARD_LCD_PCLK_HZ       (26 * 1000 * 1000)
#define BOARD_LCD_VSYNC_PIN     GPIO_NUM_3
#define BOARD_LCD_HSYNC_PIN     GPIO_NUM_46
#define BOARD_LCD_DE_PIN        GPIO_NUM_5
#define BOARD_LCD_PCLK_PIN      GPIO_NUM_7

static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_io_ext_dev = NULL;
static uint8_t s_io_ext_out_val = 0xFF;

static esp_err_t io_ext_write_reg(uint8_t reg, uint8_t val)
{
    if (!s_io_ext_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_io_ext_dev, buf, sizeof(buf), 100);
}

static void io_ext_set_pin(uint8_t pin, uint8_t level)
{
    if (level) {
        s_io_ext_out_val |= (uint8_t)(1U << pin);
    } else {
        s_io_ext_out_val &= (uint8_t)~(1U << pin);
    }
    esp_err_t err = io_ext_write_reg(IO_EXT_REG_OUTPUT, s_io_ext_out_val);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IO_EXT write pin %u failed: %s", pin, esp_err_to_name(err));
    }
}

void board_7b_set_backlight(uint8_t percent)
{
    if (percent == 0) {
        io_ext_set_pin(IO_EXT_PIN_BL_EN, 0);
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    io_ext_set_pin(IO_EXT_PIN_BL_EN, 1);

    /* Waveshare 7B IO extension PWM is active-low (0 = brightest, 97 = dimmest) */
    uint8_t inv = (uint8_t)(100 - percent);
    if (inv > 95) {
        inv = 95;
    }
    uint8_t pwm_reg = (uint8_t)((uint32_t)inv * 255 / 100);
    io_ext_write_reg(IO_EXT_REG_PWM, pwm_reg);
}

uint16_t board_7b_read_battery_mv(void)
{
    if (!s_io_ext_dev) {
        return 0;
    }
    const int samples = 8;
    uint32_t sum = 0;
    int good = 0;
    uint8_t reg = IO_EXT_REG_ADC;

    for (int i = 0; i < samples; i++) {
        uint8_t rx[2] = {0};
        if (i2c_master_transmit_receive(s_io_ext_dev, &reg, 1, rx, 2, 50) == ESP_OK) {
            uint16_t raw = (uint16_t)(((uint16_t)rx[1] << 8) | rx[0]);
            if (raw <= 1023) {
                sum += raw;
                good++;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }

    if (good == 0) {
        return 0;
    }

    /* Waveshare 7B CH32V003 ADC: 10-bit (0..1023), calibrated against 3.94V actual (was 5.30V at 9900mV FS) */
    uint32_t avg_raw = (sum + (uint32_t)(good / 2)) / (uint32_t)good;
    uint32_t mv = (avg_raw * 7360U + 511U) / 1023U;
    return (uint16_t)mv;
}

static esp_err_t init_i2c_and_io_ext(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_PIN,
        .scl_io_num = BOARD_I2C_SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &s_i2c_bus));

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = IO_EXT_ADDR,
        .scl_speed_hz = BOARD_I2C_FREQ_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_io_ext_dev));

    /* Configure all 8 IO extension pins as outputs */
    esp_err_t err = io_ext_write_reg(IO_EXT_REG_MODE, 0xFF);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IO extension (0x24) not responding: %s", esp_err_to_name(err));
    }
    /* Keep IO5=0 so GPIO19/20 stay routed to USB (not CAN) */
    s_io_ext_out_val = (uint8_t)(0xFFU & ~(1U << IO_EXT_PIN_USB_CAN));
    io_ext_write_reg(IO_EXT_REG_OUTPUT, s_io_ext_out_val);
    return ESP_OK;
}

static esp_err_t init_touch_gt911(esp_lcd_touch_handle_t *out_touch)
{
    /* Reset GT911 with INT low to lock I2C address to 0x5D */
    gpio_config_t int_cfg = {
        .pin_bit_mask = (1ULL << BOARD_TOUCH_INT_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&int_cfg);

    io_ext_set_pin(IO_EXT_PIN_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_level(BOARD_TOUCH_INT_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    io_ext_set_pin(IO_EXT_PIN_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    /* Switch INT pin to input so GT911 can drive it */
    int_cfg.mode = GPIO_MODE_INPUT;
    gpio_config(&int_cfg);

    esp_lcd_panel_io_handle_t tp_io_handle = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    tp_io_cfg.scl_speed_hz = BOARD_I2C_FREQ_HZ;

    esp_err_t err = esp_lcd_new_panel_io_i2c(s_i2c_bus, &tp_io_cfg, &tp_io_handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GT911 panel IO init failed: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = BOARD_TOUCH_INT_PIN,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };

    err = esp_lcd_touch_new_i2c_gt911(tp_io_handle, &tp_cfg, out_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GT911 init failed (touch disabled): %s", esp_err_to_name(err));
        *out_touch = NULL;
        return err;
    }

    ESP_LOGI(TAG, "GT911 touch initialized");
    return ESP_OK;
}

static esp_err_t init_rgb_lcd(esp_lcd_panel_handle_t *out_panel)
{
    ESP_LOGI(TAG, "Initializing 1024x600 RGB LCD panel");

    esp_lcd_rgb_panel_config_t panel_cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = BOARD_LCD_PCLK_HZ,
            .h_res = BOARD_LCD_H_RES,
            .v_res = BOARD_LCD_V_RES,
            .hsync_pulse_width = 162,
            .hsync_back_porch = 152,
            .hsync_front_porch = 48,
            .vsync_pulse_width = 45,
            .vsync_back_porch = 13,
            .vsync_front_porch = 3,
            .flags = {
                .pclk_active_neg = 1,
            },
        },
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .bounce_buffer_size_px = BOARD_LCD_H_RES * 20,
        .dma_burst_size = 64,
        .hsync_gpio_num = BOARD_LCD_HSYNC_PIN,
        .vsync_gpio_num = BOARD_LCD_VSYNC_PIN,
        .de_gpio_num = BOARD_LCD_DE_PIN,
        .pclk_gpio_num = BOARD_LCD_PCLK_PIN,
        .disp_gpio_num = GPIO_NUM_NC,
        .data_gpio_nums = {
            GPIO_NUM_14, /* B3 */
            GPIO_NUM_38, /* B4 */
            GPIO_NUM_18, /* B5 */
            GPIO_NUM_17, /* B6 */
            GPIO_NUM_10, /* B7 */
            GPIO_NUM_39, /* G2 */
            GPIO_NUM_0,  /* G3 */
            GPIO_NUM_45, /* G4 */
            GPIO_NUM_48, /* G5 */
            GPIO_NUM_47, /* G6 */
            GPIO_NUM_21, /* G7 */
            GPIO_NUM_1,  /* R3 */
            GPIO_NUM_2,  /* R4 */
            GPIO_NUM_42, /* R5 */
            GPIO_NUM_41, /* R6 */
            GPIO_NUM_40, /* R7 */
        },
        .flags = {
            .fb_in_psram = 1,
        },
    };

    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&panel_cfg, out_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(*out_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(*out_panel));
    return ESP_OK;
}

esp_err_t board_7b_init(board_7b_handles_t *out_handles)
{
    memset(out_handles, 0, sizeof(*out_handles));

    ESP_ERROR_CHECK(init_i2c_and_io_ext());
    (void)init_touch_gt911(&out_handles->touch);
    ESP_ERROR_CHECK(init_rgb_lcd(&out_handles->panel));

    /* Turn backlight on at 100% */
    board_7b_set_backlight(100);
    return ESP_OK;
}
