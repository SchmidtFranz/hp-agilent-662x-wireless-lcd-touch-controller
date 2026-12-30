/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include "espnow_link.h"
#include "psu_state.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_mac.h"

static const char *TAG = "espnow_link";
static const uint8_t BRIDGE_PEER_MAC[6] = PSU_BRIDGE_MAC_INIT;

static uint32_t s_session_id = 0;
static uint32_t s_tx_seq = 1;
static volatile bool s_watchdog_en = true;
static volatile uint8_t s_gpib_addr = 1;
static volatile int64_t s_last_telem_us = 0;
static volatile bool s_ever_connected = false;

static SemaphoreHandle_t s_ack_sem = NULL;
static volatile uint32_t s_pending_ack_seq = 0;
static volatile bool s_ack_received = false;

typedef struct {
    bool is_all_off;
    uint8_t ch;
    uint8_t field_mask;
    bool output_on;
    bool ocp_en;
    uint32_t vset_mv;
    uint32_t iset_ma;
    uint32_t ovp_mv;
} tx_cmd_req_t;

static QueueHandle_t s_tx_queue = NULL;

static void send_packet_crc(void *pkt, size_t total_len)
{
    uint16_t crc = psu_crc16_ccitt(pkt, total_len - sizeof(uint16_t));
    memcpy((uint8_t *)pkt + total_len - sizeof(uint16_t), &crc, sizeof(uint16_t));
    esp_err_t err = esp_now_send(BRIDGE_PEER_MAC, (const uint8_t *)pkt, total_len);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_now_send failed: %s", esp_err_to_name(err));
    }
}

static void on_espnow_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (!info || !data || len < (int)(sizeof(psu_pkt_hdr_t) + sizeof(uint16_t))) {
        return;
    }
    if (memcmp(info->src_addr, BRIDGE_PEER_MAC, 6) != 0) {
        return;
    }

    const psu_pkt_hdr_t *hdr = (const psu_pkt_hdr_t *)data;
    if (hdr->magic != PSU_PROTO_MAGIC || hdr->version != PSU_PROTO_VERSION) {
        return;
    }

    uint16_t rx_crc = 0;
    memcpy(&rx_crc, data + len - sizeof(uint16_t), sizeof(uint16_t));
    uint16_t calc_crc = psu_crc16_ccitt(data, (size_t)len - sizeof(uint16_t));
    if (rx_crc != calc_crc) {
        ESP_LOGW(TAG, "Bad CRC16 from bridge");
        return;
    }

    if (hdr->msg_type == PSU_MSG_ACK && len == (int)sizeof(psu_pkt_ack_t)) {
        const psu_pkt_ack_t *ack = (const psu_pkt_ack_t *)data;
        if (ack->ack_seq_id == s_pending_ack_seq) {
            s_ack_received = true;
            if (s_ack_sem) {
                xSemaphoreGive(s_ack_sem);
            }
        }
        return;
    }

    if (hdr->msg_type == PSU_MSG_TELEMETRY && len == (int)sizeof(psu_pkt_telemetry_t)) {
        const psu_pkt_telemetry_t *tel = (const psu_pkt_telemetry_t *)data;
        s_last_telem_us = esp_timer_get_time();
        s_ever_connected = true;
        psu_state_apply_telemetry(tel);
        return;
    }
}

static void cmd_tx_task(void *arg)
{
    (void)arg;
    tx_cmd_req_t req;
    while (1) {
        if (xQueueReceive(s_tx_queue, &req, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (!s_ever_connected) {
            continue;
        }

        if (req.is_all_off) {
            psu_pkt_cmd_all_off_t pkt = {0};
            pkt.hdr.magic      = PSU_PROTO_MAGIC;
            pkt.hdr.version    = PSU_PROTO_VERSION;
            pkt.hdr.msg_type   = PSU_MSG_CMD_ALL_OFF;
            pkt.hdr.session_id = s_session_id;
            pkt.hdr.seq_id     = s_tx_seq++;

            s_pending_ack_seq = pkt.hdr.seq_id;
            s_ack_received = false;
            xSemaphoreTake(s_ack_sem, 0);

            for (int attempt = 0; attempt < 4; attempt++) {
                send_packet_crc(&pkt, sizeof(pkt));
                if (xSemaphoreTake(s_ack_sem, pdMS_TO_TICKS(300)) == pdTRUE && s_ack_received) {
                    break;
                }
            }
            if (!s_ack_received) {
                ESP_LOGW(TAG, "No ACK for ALL_OFF cmd seq=%lu", (unsigned long)pkt.hdr.seq_id);
            }
            continue;
        }

        /* Coalesce consecutive queued SET commands for the same channel so rapid taps
         * jump straight to the latest state without piling up stale GPIB writes. */
        tx_cmd_req_t next;
        while (xQueuePeek(s_tx_queue, &next, 0) == pdTRUE && !next.is_all_off && next.ch == req.ch) {
            xQueueReceive(s_tx_queue, &next, 0);
            req.field_mask |= next.field_mask;
            if (next.field_mask & PSU_CMD_FIELD_VSET) req.vset_mv = next.vset_mv;
            if (next.field_mask & PSU_CMD_FIELD_ISET) req.iset_ma = next.iset_ma;
            if (next.field_mask & PSU_CMD_FIELD_OUT)  req.output_on = next.output_on;
            if (next.field_mask & PSU_CMD_FIELD_OVP)  req.ovp_mv = next.ovp_mv;
            if (next.field_mask & PSU_CMD_FIELD_OCP)  req.ocp_en = next.ocp_en;
        }

        psu_pkt_cmd_set_t pkt = {0};
        pkt.hdr.magic      = PSU_PROTO_MAGIC;
        pkt.hdr.version    = PSU_PROTO_VERSION;
        pkt.hdr.msg_type   = PSU_MSG_CMD_SET;
        pkt.hdr.session_id = s_session_id;
        pkt.hdr.seq_id     = s_tx_seq++;
        pkt.channel        = req.ch;
        pkt.field_mask     = req.field_mask;
        pkt.output_on      = req.output_on ? 1 : 0;
        pkt.ocp_en         = req.ocp_en ? 1 : 0;
        pkt.vset_mv        = req.vset_mv;
        pkt.iset_ma        = req.iset_ma;
        pkt.ovp_mv         = req.ovp_mv;

        s_pending_ack_seq = pkt.hdr.seq_id;
        s_ack_received = false;
        xSemaphoreTake(s_ack_sem, 0);

        for (int attempt = 0; attempt < 3; attempt++) {
            send_packet_crc(&pkt, sizeof(pkt));
            if (xSemaphoreTake(s_ack_sem, pdMS_TO_TICKS(320)) == pdTRUE && s_ack_received) {
                break;
            }
        }
        if (!s_ack_received) {
            ESP_LOGW(TAG, "No ACK for SET cmd seq=%lu on CH%u", (unsigned long)pkt.hdr.seq_id, req.ch + 1);
        }
    }
}

void espnow_link_send_set(uint8_t ch, uint8_t field_mask,
                          uint32_t vset_mv, uint32_t iset_ma, bool output_on)
{
    if (!s_ever_connected || !s_tx_queue) {
        /* Still in local DEMO mode until bridge is online */
        return;
    }

    tx_cmd_req_t req = {
        .is_all_off = false,
        .ch         = ch,
        .field_mask = field_mask,
        .output_on  = output_on,
        .vset_mv    = vset_mv,
        .iset_ma    = iset_ma,
    };
    if (xQueueSend(s_tx_queue, &req, 0) != pdTRUE) {
        /* Queue full: drop oldest item and push latest */
        tx_cmd_req_t dummy;
        xQueueReceive(s_tx_queue, &dummy, 0);
        xQueueSend(s_tx_queue, &req, 0);
    }
}

void espnow_link_send_prot(uint8_t ch, uint8_t field_mask,
                           uint32_t ovp_mv, bool ocp_en)
{
    if (!s_ever_connected || !s_tx_queue) {
        return;
    }

    tx_cmd_req_t req = {
        .is_all_off = false,
        .ch         = ch,
        .field_mask = field_mask,
        .ocp_en     = ocp_en,
        .ovp_mv     = ovp_mv,
    };
    if (xQueueSend(s_tx_queue, &req, 0) != pdTRUE) {
        tx_cmd_req_t dummy;
        xQueueReceive(s_tx_queue, &dummy, 0);
        xQueueSend(s_tx_queue, &req, 0);
    }
}

void espnow_link_send_all_off(void)
{
    if (!s_ever_connected || !s_tx_queue) {
        return;
    }

    tx_cmd_req_t req = { .is_all_off = true };
    /* ALL OFF preempts any pending SET commands */
    xQueueReset(s_tx_queue);
    xQueueSendToFront(s_tx_queue, &req, 0);
}

void espnow_link_set_watchdog(bool enabled)
{
    s_watchdog_en = enabled;
}

void espnow_link_set_gpib_addr(uint8_t addr)
{
    if (addr >= 1 && addr <= 30) {
        s_gpib_addr = addr;
    }
}

static void heartbeat_task(void *arg)
{
    (void)arg;
    while (1) {
        psu_pkt_heartbeat_t hb = {0};
        hb.hdr.magic       = PSU_PROTO_MAGIC;
        hb.hdr.version     = PSU_PROTO_VERSION;
        hb.hdr.msg_type    = PSU_MSG_HEARTBEAT;
        hb.hdr.session_id  = s_session_id;
        hb.hdr.seq_id      = s_tx_seq++;
        hb.watchdog_enable = s_watchdog_en ? 1 : 0;
        hb.gpib_addr       = s_gpib_addr;
        send_packet_crc(&hb, sizeof(hb));

        /* Detect link loss on display side if bridge stops sending telemetry */
        if (s_ever_connected) {
            int64_t age_ms = (esp_timer_get_time() - s_last_telem_us) / 1000LL;
            if (age_ms > 2500) {
                psu_state_set_link_lost();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(PSU_HEARTBEAT_INTERVAL_MS));
    }
}

esp_err_t espnow_link_init(void)
{
    s_session_id = esp_random();
    s_ack_sem = xSemaphoreCreateBinary();
    s_tx_queue = xQueueCreate(16, sizeof(tx_cmd_req_t));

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
    ESP_LOGI(TAG, "LCD ESP-NOW MAC: %02X:%02X:%02X:%02X:%02X:%02X -> Bridge %02X:%02X:%02X:%02X:%02X:%02X (ch %d)",
             my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5],
             BRIDGE_PEER_MAC[0], BRIDGE_PEER_MAC[1], BRIDGE_PEER_MAC[2],
             BRIDGE_PEER_MAC[3], BRIDGE_PEER_MAC[4], BRIDGE_PEER_MAC[5],
             PSU_ESPNOW_CHANNEL);

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(on_espnow_recv));

    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, BRIDGE_PEER_MAC, 6);
    peer.channel = PSU_ESPNOW_CHANNEL;
    peer.encrypt = false;
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    /* Pin heartbeat + async command TX tasks to Core 0 (opposite LVGL on Core 1) */
    xTaskCreatePinnedToCore(heartbeat_task, "espnow_hb", 4096, NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(cmd_tx_task, "espnow_tx", 4096, NULL, 4, NULL, 0);
    return ESP_OK;
}
