/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_mac.h"
#include "nvs_flash.h"

#include "psu_protocol.h"
#include "ar488_6624a.h"

static const char *TAG = "psu_bridge";
static const uint8_t LCD_PEER_MAC[6] = PSU_LCD_MAC_INIT;

#define STATUS_LED_PIN  GPIO_NUM_2

typedef struct {
    uint8_t msg_type;
    union {
        psu_pkt_cmd_set_t set_cmd;
        psu_pkt_cmd_all_off_t all_off;
    } u;
} queued_cmd_t;

static QueueHandle_t s_cmd_queue = NULL;
static volatile int64_t s_last_rx_us = 0;
static volatile bool s_ever_linked = false;
static volatile bool s_watchdog_enabled = true;
static volatile bool s_failsafe_tripped = false;
static volatile uint8_t s_fault_flags = PSU_FAULT_NONE;
static volatile uint8_t s_gpib_addr = HP6624A_GPIB_ADDR;
static volatile uint8_t s_pending_gpib_addr = 0;

static uint32_t s_last_session_id = 0;
static uint32_t s_last_seq_id = 0;
static psu_pkt_ack_t s_last_ack;
static uint32_t s_tx_seq = 1;

static psu_ch_telemetry_t s_telem[PSU_NUM_CHANNELS];

static void send_ack(uint32_t session_id, uint32_t ack_seq_id, uint8_t status,
                     uint8_t ch, uint32_t vset_mv, uint32_t iset_ma)
{
    psu_pkt_ack_t pkt = {0};
    pkt.hdr.magic      = PSU_PROTO_MAGIC;
    pkt.hdr.version    = PSU_PROTO_VERSION;
    pkt.hdr.msg_type   = PSU_MSG_ACK;
    pkt.hdr.session_id = session_id;
    pkt.hdr.seq_id     = s_tx_seq++;
    pkt.ack_seq_id     = ack_seq_id;
    pkt.status         = status;
    pkt.channel        = ch;
    pkt.confirmed_vset_mv = vset_mv;
    pkt.confirmed_iset_ma = iset_ma;
    pkt.crc16 = psu_crc16_ccitt(&pkt, sizeof(pkt) - sizeof(pkt.crc16));

    s_last_ack = pkt;
    esp_now_send(LCD_PEER_MAC, (const uint8_t *)&pkt, sizeof(pkt));
}

static void send_telemetry(void)
{
    psu_pkt_telemetry_t pkt = {0};
    pkt.hdr.magic       = PSU_PROTO_MAGIC;
    pkt.hdr.version     = PSU_PROTO_VERSION;
    pkt.hdr.msg_type    = PSU_MSG_TELEMETRY;
    pkt.hdr.session_id  = s_last_session_id;
    pkt.hdr.seq_id      = s_tx_seq++;
    pkt.fault_flags     = s_fault_flags;
    pkt.watchdog_active = s_watchdog_enabled ? 1 : 0;
    pkt.uptime_s        = (uint16_t)(esp_timer_get_time() / 1000000ULL);
    memcpy(pkt.ch, s_telem, sizeof(s_telem));
    pkt.crc16 = psu_crc16_ccitt(&pkt, sizeof(pkt) - sizeof(pkt.crc16));

    esp_now_send(LCD_PEER_MAC, (const uint8_t *)&pkt, sizeof(pkt));
}

static void on_espnow_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (!info || !data || len < (int)(sizeof(psu_pkt_hdr_t) + sizeof(uint16_t))) {
        return;
    }

    /* Strict peer MAC whitelist */
    if (memcmp(info->src_addr, LCD_PEER_MAC, 6) != 0) {
        return;
    }

    const psu_pkt_hdr_t *hdr = (const psu_pkt_hdr_t *)data;
    if (hdr->magic != PSU_PROTO_MAGIC || hdr->version != PSU_PROTO_VERSION) {
        return;
    }

    /* Application-layer CRC-16 check */
    uint16_t rx_crc = 0;
    memcpy(&rx_crc, data + len - sizeof(uint16_t), sizeof(uint16_t));
    uint16_t calc_crc = psu_crc16_ccitt(data, (size_t)len - sizeof(uint16_t));
    if (rx_crc != calc_crc) {
        ESP_LOGW(TAG, "Dropped packet with bad CRC16 (rx=0x%04X calc=0x%04X)", rx_crc, calc_crc);
        return;
    }

    /* Valid authenticated packet refreshes watchdog timer */
    s_last_rx_us = esp_timer_get_time();
    s_ever_linked = true;

    if (hdr->msg_type == PSU_MSG_HEARTBEAT && len == (int)sizeof(psu_pkt_heartbeat_t)) {
        const psu_pkt_heartbeat_t *hb = (const psu_pkt_heartbeat_t *)data;
        s_watchdog_enabled = (hb->watchdog_enable != 0);
        if (hb->gpib_addr >= 1 && hb->gpib_addr <= 30 && hb->gpib_addr != s_gpib_addr) {
            s_pending_gpib_addr = hb->gpib_addr;
        }
        return;
    }

    if (hdr->msg_type == PSU_MSG_CMD_ALL_OFF && len == (int)sizeof(psu_pkt_cmd_all_off_t)) {
        queued_cmd_t q = { .msg_type = PSU_MSG_CMD_ALL_OFF };
        memcpy(&q.u.all_off, data, sizeof(q.u.all_off));
        /* ALL OFF jumps to the front of the queue! */
        xQueueSendToFront(s_cmd_queue, &q, 0);
        return;
    }

    if (hdr->msg_type == PSU_MSG_CMD_SET && len == (int)sizeof(psu_pkt_cmd_set_t)) {
        queued_cmd_t q = { .msg_type = PSU_MSG_CMD_SET };
        memcpy(&q.u.set_cmd, data, sizeof(q.u.set_cmd));
        xQueueSend(s_cmd_queue, &q, 0);
        return;
    }
}

static void init_espnow(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(PSU_ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE));

    uint8_t my_mac[6] = {0};
    esp_read_mac(my_mac, ESP_MAC_WIFI_STA);
    ESP_LOGI(TAG, "PSU Bridge MAC: %02X:%02X:%02X:%02X:%02X:%02X (ch %d)",
             my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5], PSU_ESPNOW_CHANNEL);

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(on_espnow_recv));

    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, LCD_PEER_MAC, 6);
    peer.channel = PSU_ESPNOW_CHANNEL;
    peer.encrypt = false;
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));
}

static uint8_t load_saved_gpib_addr(void)
{
    nvs_handle_t h;
    uint8_t addr = HP6624A_GPIB_ADDR;
    if (nvs_open("psu_cfg", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, "gpib_addr", &v) == ESP_OK && v >= 1 && v <= 30) {
            addr = v;
        }
        nvs_close(h);
    }
    return addr;
}

static void save_gpib_addr(uint8_t addr)
{
    nvs_handle_t h;
    if (nvs_open("psu_cfg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "gpib_addr", addr);
        nvs_commit(h);
        nvs_close(h);
    }
}

static bool has_pending_cmd(void)
{
    return (s_cmd_queue != NULL) && (uxQueueMessagesWaiting(s_cmd_queue) > 0);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_gpib_addr = load_saved_gpib_addr();

    gpio_config_t led_cfg = {
        .pin_bit_mask = (1ULL << STATUS_LED_PIN),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&led_cfg);

    s_cmd_queue = xQueueCreate(16, sizeof(queued_cmd_t));
    init_espnow();
    ar488_6624a_init(s_gpib_addr);

    /* Safe boot: ensure all 4 outputs start OFF */
    ESP_LOGI(TAG, "Safe boot: turning all 4 HP 6624A outputs OFF");
    (void)ar488_6624a_all_off();

    uint8_t poll_ch = 0;
    uint32_t poll_round = 0;
    int64_t last_telem_us = 0;
    uint32_t led_div = 0;

    while (1) {
        /* 0. Apply any GPIB address change sent from the LCD */
        uint8_t new_addr = s_pending_gpib_addr;
        if (new_addr >= 1 && new_addr <= 30) {
            s_pending_gpib_addr = 0;
            if (new_addr != s_gpib_addr) {
                s_gpib_addr = new_addr;
                ar488_6624a_set_addr(new_addr);
                save_gpib_addr(new_addr);
            }
        }

        /* 1. Autonomous heartbeat failsafe watchdog */
        int64_t now_us = esp_timer_get_time();
        bool link_alive = s_ever_linked && ((now_us - s_last_rx_us) < (int64_t)PSU_WATCHDOG_TIMEOUT_MS * 1000LL);

        if (s_ever_linked && s_watchdog_enabled && !link_alive && !s_failsafe_tripped) {
            ESP_LOGE(TAG, "HEARTBEAT TIMEOUT (>%d ms)! Triggering FAILSAFE ALL OFF!", PSU_WATCHDOG_TIMEOUT_MS);
            s_failsafe_tripped = true;
            s_fault_flags |= PSU_FAULT_WATCHDOG;
            (void)ar488_6624a_all_off();
            for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
                s_telem[i].output_on = 0;
                s_telem[i].reg_mode = PSU_REG_OFF;
            }
        }

        /* 2. Process any queued commands with priority over polling */
        queued_cmd_t q;
        while (xQueueReceive(s_cmd_queue, &q, 0) == pdTRUE) {
            if (q.msg_type == PSU_MSG_CMD_ALL_OFF) {
                uint32_t sid = q.u.all_off.hdr.session_id;
                uint32_t seq = q.u.all_off.hdr.seq_id;
                /* Update UI immediately after chained OFF, then verify */
                for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
                    s_telem[i].output_on = 0;
                    s_telem[i].reg_mode = PSU_REG_OFF;
                }
                esp_err_t err = ar488_6624a_all_off();
                s_failsafe_tripped = false;
                s_fault_flags &= (uint8_t)~PSU_FAULT_WATCHDOG;
                send_ack(sid, seq, (err == ESP_OK) ? 0 : 1, 0xFF, 0, 0);
                send_telemetry();
            } else if (q.msg_type == PSU_MSG_CMD_SET) {
                uint32_t sid = q.u.set_cmd.hdr.session_id;
                uint32_t seq = q.u.set_cmd.hdr.seq_id;

                /* Deduplicate retried commands */
                if (sid == s_last_session_id && seq == s_last_seq_id) {
                    esp_now_send(LCD_PEER_MAC, (const uint8_t *)&s_last_ack, sizeof(s_last_ack));
                    continue;
                }
                s_last_session_id = sid;
                s_last_seq_id = seq;

                /* Clear latched failsafe flag once user explicitly sends a new command */
                if (s_failsafe_tripped) {
                    s_failsafe_tripped = false;
                    s_fault_flags &= (uint8_t)~PSU_FAULT_WATCHDOG;
                }

                uint32_t v_rb = s_telem[q.u.set_cmd.channel].vset_mv;
                uint32_t i_rb = s_telem[q.u.set_cmd.channel].iset_ma;
                esp_err_t err = ar488_6624a_apply_cmd(&q.u.set_cmd, &v_rb, &i_rb);
                send_ack(sid, seq, (err == ESP_OK) ? 0 : 1, q.u.set_cmd.channel, v_rb, i_rb);
                if (err == ESP_OK) {
                    s_fault_flags &= (uint8_t)~PSU_FAULT_GPIB_COMM;
                    if (q.u.set_cmd.field_mask & PSU_CMD_FIELD_VSET) {
                        s_telem[q.u.set_cmd.channel].vset_mv = v_rb;
                    }
                    if (q.u.set_cmd.field_mask & PSU_CMD_FIELD_ISET) {
                        s_telem[q.u.set_cmd.channel].iset_ma = i_rb;
                    }
                    if (q.u.set_cmd.field_mask & PSU_CMD_FIELD_OUT) {
                        s_telem[q.u.set_cmd.channel].output_on = q.u.set_cmd.output_on;
                        if (!q.u.set_cmd.output_on) {
                            s_telem[q.u.set_cmd.channel].reg_mode = PSU_REG_OFF;
                        }
                        /* Poll this channel next so live V/I reflects the turn-on/off immediately */
                        poll_ch = q.u.set_cmd.channel;
                    }
                    send_telemetry();
                }
            }
        }

        /* 3. Smart round-robin poll: prioritize ON channels for fast live V/I updates;
         *    refresh OFF channels & setpoints periodically (catches front-panel edits). */
        static uint8_t s_comm_err_cnt = 0;
        bool full_poll = (poll_round == 0) || ((poll_round % 10) == 0);
        bool ch_active = (s_telem[poll_ch].output_on != 0) ||
                         (s_telem[poll_ch].vout_mv > 50) ||
                         (s_telem[poll_ch].iout_ma > 20);
        bool should_poll = full_poll || ch_active || ((poll_round % 6) == 0);

        if (!should_poll) {
            poll_ch = (uint8_t)((poll_ch + 1) % PSU_NUM_CHANNELS);
            if (poll_ch == 0) {
                poll_round++;
            }
            if (xQueuePeek(s_cmd_queue, &q, pdMS_TO_TICKS(5)) == pdTRUE) {
                continue;
            }
            continue;
        }

        bool poll_sts = ((poll_round % 2) == 0);
        esp_err_t poll_err = ar488_6624a_poll_channel(poll_ch, &s_telem[poll_ch],
                                                      poll_sts, full_poll, has_pending_cmd);
        if (poll_err == ESP_OK) {
            s_fault_flags &= (uint8_t)~PSU_FAULT_GPIB_COMM;
            s_comm_err_cnt = 0;
            poll_ch = (uint8_t)((poll_ch + 1) % PSU_NUM_CHANNELS);
            if (poll_ch == 0) {
                poll_round++;
            }
            /* Push fresh telemetry immediately after each channel updates */
            send_telemetry();
            last_telem_us = esp_timer_get_time();
        } else if (poll_err == ESP_ERR_INVALID_STATE) {
            /* Preempted by an incoming user command — service it immediately! */
            continue;
        } else {
            if (s_comm_err_cnt < 255) {
                s_comm_err_cnt++;
            }
            if (s_comm_err_cnt >= 5) {
                s_fault_flags |= PSU_FAULT_GPIB_COMM;
            }
            if (s_comm_err_cnt == 8 || (s_comm_err_cnt > 8 && (s_comm_err_cnt % 8) == 0)) {
                ESP_LOGW(TAG, "GPIB poll timeout (%u) — re-initializing AR488 for addr %u",
                         s_comm_err_cnt, s_gpib_addr);
                ar488_6624a_set_addr(s_gpib_addr);
            }
            poll_ch = (uint8_t)((poll_ch + 1) % PSU_NUM_CHANNELS);
        }

        /* 4. Push telemetry heartbeat to LCD at least every 250 ms */
        now_us = esp_timer_get_time();
        if ((now_us - last_telem_us) >= 250000LL) {
            last_telem_us = now_us;
            send_telemetry();
        }

        /* 5. Status LED: solid = linked, fast blink = fault/failsafe, slow blink = waiting */
        led_div++;
        if (s_failsafe_tripped || (s_fault_flags & PSU_FAULT_GPIB_COMM)) {
            gpio_set_level(STATUS_LED_PIN, (led_div & 1));
        } else if (link_alive) {
            gpio_set_level(STATUS_LED_PIN, 1);
        } else {
            gpio_set_level(STATUS_LED_PIN, ((led_div / 5) & 1));
        }

        /* Wake immediately if a command arrives */
        if (xQueuePeek(s_cmd_queue, &q, pdMS_TO_TICKS(5)) == pdTRUE) {
            continue;
        }
    }
}
