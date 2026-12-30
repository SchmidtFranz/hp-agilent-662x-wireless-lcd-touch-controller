/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include "ar488_6624a.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "ar488_6624a";

#define AR488_RX_BUF_SIZE       512
#define AR488_REPLY_TIMEOUT_MS  650

static void uart_send_line(const char *line)
{
    uart_write_bytes(AR488_UART_PORT, line, strlen(line));
    uart_write_bytes(AR488_UART_PORT, "\r\n", 2);
}

static int uart_read_line(char *buf, size_t max_len, uint32_t timeout_ms)
{
    size_t idx = 0;
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);

    while (idx + 1 < max_len) {
        TickType_t now = xTaskGetTickCount();
        if (now >= deadline) {
            break;
        }
        uint8_t c = 0;
        int n = uart_read_bytes(AR488_UART_PORT, &c, 1, pdMS_TO_TICKS(20));
        if (n == 1) {
            if (c == '\r') {
                continue;
            }
            if (c == '\n') {
                if (idx == 0) {
                    /* Ignore leading/stray blank lines so we don't desync the next query */
                    continue;
                }
                buf[idx] = '\0';
                return (int)idx;
            }
            buf[idx++] = (char)c;
        }
    }
    buf[idx] = '\0';
    return (idx > 0) ? (int)idx : -1;
}

static esp_err_t gpib_query(const char *cmd, char *reply, size_t reply_sz)
{
    uart_flush_input(AR488_UART_PORT);
    /* AR488 ++auto 2 automatically reads the HP 6624A reply for any command containing '?' */
    uart_send_line(cmd);

    int len = uart_read_line(reply, reply_sz, AR488_REPLY_TIMEOUT_MS);
    if (len <= 0) {
        /* Drain any late reply so it can NEVER leak into the next query/channel */
        vTaskDelay(pdMS_TO_TICKS(120));
        uart_flush_input(AR488_UART_PORT);
        return ESP_ERR_TIMEOUT;
    }
    /* Brief turnaround + flush any trailing whitespace so SoftwareSerial is back in RX */
    vTaskDelay(pdMS_TO_TICKS(10));
    uart_flush_input(AR488_UART_PORT);
    return ESP_OK;
}

static esp_err_t gpib_query_milli(const char *cmd, uint32_t *out_milli)
{
    char reply[64];
    esp_err_t err = gpib_query(cmd, reply, sizeof(reply));
    if (err != ESP_OK) {
        return err;
    }
    double val = atof(reply);
    if (val < 0.0) val = 0.0;
    *out_milli = (uint32_t)(val * 1000.0 + 0.5);
    return ESP_OK;
}

static esp_err_t gpib_query_int(const char *cmd, int *out_val)
{
    char reply[64];
    esp_err_t err = gpib_query(cmd, reply, sizeof(reply));
    if (err != ESP_OK) {
        return err;
    }
    *out_val = atoi(reply);
    return ESP_OK;
}

static void ar488_send_config(uint8_t gpib_addr)
{
    char cmd[32];
    uart_flush_input(AR488_UART_PORT);
    uart_send_line("++mode 1");
    vTaskDelay(pdMS_TO_TICKS(40));
    snprintf(cmd, sizeof(cmd), "++addr %u", gpib_addr);
    uart_send_line(cmd);
    vTaskDelay(pdMS_TO_TICKS(40));
    uart_send_line("++auto 2");
    vTaskDelay(pdMS_TO_TICKS(40));
    uart_send_line("++eoi 1");
    vTaskDelay(pdMS_TO_TICKS(40));
    uart_send_line("++eos 2");
    vTaskDelay(pdMS_TO_TICKS(40));
    uart_send_line("++ifc");
    vTaskDelay(pdMS_TO_TICKS(120));
}

esp_err_t ar488_6624a_init(uint8_t gpib_addr)
{
    uart_config_t cfg = {
        .baud_rate = AR488_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(AR488_UART_PORT, AR488_RX_BUF_SIZE, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(AR488_UART_PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(AR488_UART_PORT, AR488_UART_TX_PIN, AR488_UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    /* Wait 2.0 s so Arduino Nano finishes its bootloader on simultaneous power-up */
    vTaskDelay(pdMS_TO_TICKS(2000));

    /* Quick UART link check against AR488 (works even with no PSU attached) */
    ESP_LOGI(TAG, "UART2 init: TX=GPIO%d RX=GPIO%d baud=%d, idle RX level=%d",
             AR488_UART_TX_PIN, AR488_UART_RX_PIN, AR488_UART_BAUD, gpio_get_level(AR488_UART_RX_PIN));
    bool ver_ok = false;
    for (int attempt = 1; attempt <= 3 && !ver_ok; attempt++) {
        uart_flush_input(AR488_UART_PORT);
        uart_send_line("++ver");
        char ver[96] = {0};
        int n = uart_read_line(ver, sizeof(ver), 400);
        if (n > 0) {
            ESP_LOGI(TAG, "Nano AR488 UART OK (try %d): [%s]", attempt, ver);
            ver_ok = true;
        } else {
            ESP_LOGW(TAG, "AR488 ++ver try %d: no reply (idle=%d)", attempt, gpio_get_level(AR488_UART_RX_PIN));
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    ar488_send_config(gpib_addr);

    char id[64] = {0};
    if (gpib_query("ID?", id, sizeof(id)) == ESP_OK) {
        ESP_LOGI(TAG, "HP 6624A responded to ID?: %s", id);
    } else {
        ESP_LOGW(TAG, "No response to ID? on GPIB addr %u (Nano/PSU disconnected?)", gpib_addr);
    }
    return ESP_OK;
}

void ar488_6624a_set_addr(uint8_t gpib_addr)
{
    if (gpib_addr < 1 || gpib_addr > 30) {
        return;
    }
    ar488_send_config(gpib_addr);
    ESP_LOGI(TAG, "Configured AR488 for GPIB address %u", gpib_addr);
}

esp_err_t ar488_6624a_all_off(void)
{
    /* Chain all 4 channel OFF commands into one single HP-IB message (<50 ms) */
    uart_send_line("OUT 1,0;OUT 2,0;OUT 3,0;OUT 4,0");
    vTaskDelay(pdMS_TO_TICKS(60));

    /* Closed-loop safety verification: confirm all 4 channels report OFF */
    esp_err_t res = ESP_OK;
    char cmd[24];
    for (int ch = 1; ch <= PSU_NUM_CHANNELS; ch++) {
        snprintf(cmd, sizeof(cmd), "OUT? %d", ch);
        int state = -1;
        if (gpib_query_int(cmd, &state) != ESP_OK || state != 0) {
            /* Retry that channel individually if it didn't confirm OFF */
            snprintf(cmd, sizeof(cmd), "OUT %d,0", ch);
            uart_send_line(cmd);
            vTaskDelay(pdMS_TO_TICKS(45));
            snprintf(cmd, sizeof(cmd), "OUT? %d", ch);
            if (gpib_query_int(cmd, &state) != ESP_OK || state != 0) {
                res = ESP_FAIL;
            }
        }
    }
    return res;
}

esp_err_t ar488_6624a_apply_cmd(const psu_pkt_cmd_set_t *cmd,
                                uint32_t *out_vset_mv,
                                uint32_t *out_iset_ma)
{
    if (!cmd || cmd->channel >= PSU_NUM_CHANNELS) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t ch = cmd->channel;
    int hp_ch = ch + 1; /* HP 6624A channels are 1..4 */
    const psu_ch_limits_t *lim = &PSU_6624A_LIMITS[ch];

    /* Independent safety bounds check on PSU side */
    if ((cmd->field_mask & PSU_CMD_FIELD_VSET) && cmd->vset_mv > lim->max_mv) {
        ESP_LOGW(TAG, "Rejected VSET %lu mV > max %lu mV on CH%d",
                 (unsigned long)cmd->vset_mv, (unsigned long)lim->max_mv, hp_ch);
        return ESP_ERR_INVALID_ARG;
    }
    if ((cmd->field_mask & PSU_CMD_FIELD_ISET) && cmd->iset_ma > lim->max_ma) {
        ESP_LOGW(TAG, "Rejected ISET %lu mA > max %lu mA on CH%d",
                 (unsigned long)cmd->iset_ma, (unsigned long)lim->max_ma, hp_ch);
        return ESP_ERR_INVALID_ARG;
    }

    /* Chain all requested write commands into a single semicolon-separated HP-IB line */
    char batch[96] = {0};
    size_t pos = 0;
    char part[32];

    if (cmd->field_mask & PSU_CMD_FIELD_VSET) {
        snprintf(part, sizeof(part), "VSET %d,%lu.%03lu",
                 hp_ch, (unsigned long)(cmd->vset_mv / 1000), (unsigned long)(cmd->vset_mv % 1000));
        pos += (size_t)snprintf(batch + pos, sizeof(batch) - pos, "%s%s", pos ? ";" : "", part);
    }
    if (cmd->field_mask & PSU_CMD_FIELD_ISET) {
        snprintf(part, sizeof(part), "ISET %d,%lu.%03lu",
                 hp_ch, (unsigned long)(cmd->iset_ma / 1000), (unsigned long)(cmd->iset_ma % 1000));
        pos += (size_t)snprintf(batch + pos, sizeof(batch) - pos, "%s%s", pos ? ";" : "", part);
    }
    if (cmd->field_mask & PSU_CMD_FIELD_OVP) {
        snprintf(part, sizeof(part), "OVSET %d,%lu.%03lu",
                 hp_ch, (unsigned long)(cmd->ovp_mv / 1000), (unsigned long)(cmd->ovp_mv % 1000));
        pos += (size_t)snprintf(batch + pos, sizeof(batch) - pos, "%s%s", pos ? ";" : "", part);
    }
    if (cmd->field_mask & PSU_CMD_FIELD_OCP) {
        snprintf(part, sizeof(part), "OCP %d,%d", hp_ch, cmd->ocp_en ? 1 : 0);
        pos += (size_t)snprintf(batch + pos, sizeof(batch) - pos, "%s%s", pos ? ";" : "", part);
    }
    if (cmd->field_mask & PSU_CMD_FIELD_OUT) {
        snprintf(part, sizeof(part), "OUT %d,%d", hp_ch, cmd->output_on ? 1 : 0);
        pos += (size_t)snprintf(batch + pos, sizeof(batch) - pos, "%s%s", pos ? ";" : "", part);
    }

    if (pos > 0) {
        uart_send_line(batch);
        vTaskDelay(pdMS_TO_TICKS((cmd->field_mask & PSU_CMD_FIELD_OUT) ? 55 : 40));
    }

    /* Fast targeted readback: only query the fields that were actually changed */
    char line[32];
    uint32_t v_rb = cmd->vset_mv;
    uint32_t i_rb = cmd->iset_ma;

    if (cmd->field_mask & PSU_CMD_FIELD_VSET) {
        snprintf(line, sizeof(line), "VSET? %d", hp_ch);
        esp_err_t err = gpib_query_milli(line, &v_rb);
        if (err != ESP_OK) return err;
    }
    if (cmd->field_mask & PSU_CMD_FIELD_ISET) {
        snprintf(line, sizeof(line), "ISET? %d", hp_ch);
        esp_err_t err = gpib_query_milli(line, &i_rb);
        if (err != ESP_OK) return err;
    }
    if (cmd->field_mask & PSU_CMD_FIELD_OUT) {
        int out_rb = -1;
        snprintf(line, sizeof(line), "OUT? %d", hp_ch);
        esp_err_t err = gpib_query_int(line, &out_rb);
        if (err != ESP_OK) return err;
        if ((out_rb != 0) != (cmd->output_on != 0)) {
            return ESP_FAIL;
        }
    }

    if (out_vset_mv) *out_vset_mv = v_rb;
    if (out_iset_ma) *out_iset_ma = i_rb;
    return ESP_OK;
}

esp_err_t ar488_6624a_poll_channel(uint8_t ch, psu_ch_telemetry_t *out,
                                   bool poll_sts, bool full_poll,
                                   ar488_preempt_cb_t should_preempt)
{
    if (!out || ch >= PSU_NUM_CHANNELS) {
        return ESP_ERR_INVALID_ARG;
    }

    int hp_ch = ch + 1;
    char cmd[24];
    uint32_t vout = out->vout_mv, iout = out->iout_ma;
    uint32_t vset = out->vset_mv, iset = out->iset_ma;
    int out_on = out->output_on, sts = -1;

    if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
    snprintf(cmd, sizeof(cmd), "VOUT? %d", hp_ch);
    if (gpib_query_milli(cmd, &vout) != ESP_OK) return ESP_ERR_TIMEOUT;

    if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
    snprintf(cmd, sizeof(cmd), "IOUT? %d", hp_ch);
    if (gpib_query_milli(cmd, &iout) != ESP_OK) return ESP_ERR_TIMEOUT;

    if (poll_sts || full_poll) {
        if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
        snprintf(cmd, sizeof(cmd), "STS? %d", hp_ch);
        if (gpib_query_int(cmd, &sts) != ESP_OK) return ESP_ERR_TIMEOUT;
    }

    if (full_poll) {
        if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
        snprintf(cmd, sizeof(cmd), "VSET? %d", hp_ch);
        if (gpib_query_milli(cmd, &vset) != ESP_OK) return ESP_ERR_TIMEOUT;

        if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
        snprintf(cmd, sizeof(cmd), "ISET? %d", hp_ch);
        if (gpib_query_milli(cmd, &iset) != ESP_OK) return ESP_ERR_TIMEOUT;

        if (should_preempt && should_preempt()) return ESP_ERR_INVALID_STATE;
        snprintf(cmd, sizeof(cmd), "OUT? %d", hp_ch);
        if (gpib_query_int(cmd, &out_on) != ESP_OK) return ESP_ERR_TIMEOUT;
    }

    /* Sanity-check parsed readings against HP 6624A channel limits to reject any stray/desynced reply */
    const psu_ch_limits_t *lim = &PSU_6624A_LIMITS[ch];
    if (vout > lim->max_mv + 2000U || iout > lim->max_ma + 1000U ||
        vset > lim->max_mv + 500U  || iset > lim->max_ma + 500U) {
        ESP_LOGW(TAG, "Rejected out-of-range reading on CH%d (V=%lu I=%lu)",
                 hp_ch, (unsigned long)vout, (unsigned long)iout);
        vTaskDelay(pdMS_TO_TICKS(80));
        uart_flush_input(AR488_UART_PORT);
        return ESP_ERR_INVALID_RESPONSE;
    }

    out->vout_mv   = vout;
    out->iout_ma   = iout;
    out->vset_mv   = vset;
    out->iset_ma   = iset;
    out->output_on = (out_on != 0) ? 1 : 0;

    if (sts >= 0) {
        /* HP 6624A STS? bitmask: bit0=CV, bit1=CC, bit3=OVP, bit5=OCP */
        if (sts & (1 << 3)) {
            out->reg_mode = PSU_REG_OVP;
        } else if (sts & (1 << 5)) {
            out->reg_mode = PSU_REG_OCP;
        } else if (!out->output_on) {
            out->reg_mode = PSU_REG_OFF;
        } else if (sts & (1 << 1)) {
            out->reg_mode = PSU_REG_CC;
        } else if (sts & (1 << 0)) {
            out->reg_mode = PSU_REG_CV;
        } else {
            out->reg_mode = PSU_REG_OFF;
        }
    }

    return ESP_OK;
}
