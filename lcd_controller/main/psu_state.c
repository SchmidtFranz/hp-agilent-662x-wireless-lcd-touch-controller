/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include "psu_state.h"
#include "espnow_link.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "nvs.h"

static psu_system_state_t s_state;
static SemaphoreHandle_t s_mutex = NULL;
static bool s_restore_setpoints_pending = true;

static const char *MODEL_NAMES[PSU_MODEL_COUNT] = {
    "6621A", "6622A", "6623A", "6624A", "6625A",
    "6626A", "6627A", "6628A", "6629A", "CUSTOM",
};

const char *psu_model_name(uint8_t model_id)
{
    if (model_id >= PSU_MODEL_COUNT) return "6624A";
    return MODEL_NAMES[model_id];
}

void psu_model_get_preset(uint8_t model_id, psu_profile_t *out)
{
    memset(out, 0, sizeof(*out));
    out->model_id = (model_id < PSU_MODEL_COUNT) ? model_id : PSU_MODEL_6624A;

    const psu_ch_range_t r20_10 = { 0, 20000, 0, 10000 };
    const psu_ch_range_t r50_4  = { 0, 50000, 0,  4000 };
    const psu_ch_range_t r20_5  = { 0, 20000, 0,  5000 };
    const psu_ch_range_t r50_2  = { 0, 50000, 0,  2000 };
    const psu_ch_range_t r50_1  = { 0, 50000, 0,  1000 };

    switch (out->model_id) {
        case PSU_MODEL_6621A:
            out->num_channels = 2;
            out->ch[0] = r20_10; out->ch[1] = r20_10;
            out->ch[2] = r20_10; out->ch[3] = r20_10;
            break;
        case PSU_MODEL_6622A:
            out->num_channels = 2;
            out->ch[0] = r50_4; out->ch[1] = r50_4;
            out->ch[2] = r50_4; out->ch[3] = r50_4;
            break;
        case PSU_MODEL_6623A:
            out->num_channels = 3;
            out->ch[0] = r20_10; out->ch[1] = r50_4; out->ch[2] = r20_5;
            out->ch[3] = r20_5;
            break;
        case PSU_MODEL_6625A:
        case PSU_MODEL_6628A:
            out->num_channels = 2;
            out->ch[0] = r50_1; out->ch[1] = r50_1;
            out->ch[2] = r50_1; out->ch[3] = r50_1;
            break;
        case PSU_MODEL_6626A:
        case PSU_MODEL_6629A:
            out->num_channels = 4;
            for (int i = 0; i < 4; i++) out->ch[i] = r50_1;
            break;
        case PSU_MODEL_6627A:
            out->num_channels = 4;
            for (int i = 0; i < 4; i++) out->ch[i] = r50_2;
            break;
        case PSU_MODEL_6624A:
        case PSU_MODEL_CUSTOM:
        default:
            out->num_channels = 4;
            out->ch[0] = r20_5; out->ch[1] = r20_5;
            out->ch[2] = r50_2; out->ch[3] = r50_2;
            break;
    }
}

static void save_setpoints_nvs(void)
{
    uint32_t vsets[PSU_NUM_CHANNELS];
    uint32_t isets[PSU_NUM_CHANNELS];
    uint32_t ovps[PSU_NUM_CHANNELS];
    uint8_t  ocps[PSU_NUM_CHANNELS];
    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        vsets[i] = s_state.ch[i].vset_mv;
        isets[i] = s_state.ch[i].iset_ma;
        ovps[i]  = s_state.ch[i].ovp_mv;
        ocps[i]  = s_state.ch[i].ocp_en;
    }
    nvs_handle_t h;
    if (nvs_open("psu_cfg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "vset_arr", vsets, sizeof(vsets));
        nvs_set_blob(h, "iset_arr", isets, sizeof(isets));
        nvs_set_blob(h, "ovp_arr",  ovps,  sizeof(ovps));
        nvs_set_blob(h, "ocp_arr",  ocps,  sizeof(ocps));
        nvs_commit(h);
        nvs_close(h);
    }
}

static void save_profile_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open("psu_cfg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "model_id", s_state.profile.model_id);
        nvs_set_blob(h, "custom_cfg", &s_state.custom_profile, sizeof(s_state.custom_profile));
        nvs_commit(h);
        nvs_close(h);
    }
}

/* Simulated bench load resistances in milliohms for realistic DEMO mode */
static const uint32_t s_demo_load_mohm[PSU_NUM_CHANNELS] = {
    5100,   /* CH1: ~5.1 Ohm -> at 5.0V draws ~0.98A (CV) */
    10000,  /* CH2: ~10 Ohm  -> at 3.3V draws ~0.33A (CV) */
    15000,  /* CH3: ~15 Ohm  -> at 12V / 0.5A limit hits CC (7.5V, 0.50A) */
    60000,  /* CH4: ~60 Ohm  -> at 24V draws ~0.40A (CV) */
};

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void psu_state_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    memset(&s_state, 0, sizeof(s_state));

    s_state.link_state = PSU_LINK_DEMO;
    s_state.watchdog_enabled = true;
    s_state.gpib_addr = 1;
    s_state.brightness_pct = 100;
    s_state.battery_present = false;
    s_state.battery_mv = 0;
    s_state.battery_pct = 0;

    /* Default profiles */
    psu_model_get_preset(PSU_MODEL_6624A, &s_state.profile);
    psu_model_get_preset(PSU_MODEL_CUSTOM, &s_state.custom_profile);

    /* Default bench setpoints & protection (outputs ALWAYS start OFF on boot) */
    uint32_t def_v[PSU_NUM_CHANNELS]   = {  5000,  3300, 12000, 24000 };
    uint32_t def_i[PSU_NUM_CHANNELS]   = {  1500,  1000,   500,   800 };
    uint32_t def_ovp[PSU_NUM_CHANNELS] = { 22000, 22000, 55000, 55000 };
    uint8_t  def_ocp[PSU_NUM_CHANNELS] = {     0,     0,     0,     0 };
    bool have_ovp_nvs = false;

    /* Load persisted GPIB address, PSU model, custom limits, setpoints, and OVP/OCP from NVS */
    nvs_handle_t h;
    if (nvs_open("psu_cfg", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, "gpib_addr", &v) == ESP_OK && v >= 1 && v <= 30) {
            s_state.gpib_addr = v;
        }
        size_t sz = sizeof(s_state.custom_profile);
        psu_profile_t tmp_custom;
        if (nvs_get_blob(h, "custom_cfg", &tmp_custom, &sz) == ESP_OK &&
            sz == sizeof(tmp_custom) && tmp_custom.num_channels >= 1 && tmp_custom.num_channels <= 4) {
            tmp_custom.model_id = PSU_MODEL_CUSTOM;
            s_state.custom_profile = tmp_custom;
        }
        uint8_t mid = PSU_MODEL_6624A;
        if (nvs_get_u8(h, "model_id", &mid) == ESP_OK && mid < PSU_MODEL_COUNT) {
            if (mid == PSU_MODEL_CUSTOM) {
                s_state.profile = s_state.custom_profile;
            } else {
                psu_model_get_preset(mid, &s_state.profile);
            }
        }
        sz = sizeof(def_v);
        (void)nvs_get_blob(h, "vset_arr", def_v, &sz);
        sz = sizeof(def_i);
        (void)nvs_get_blob(h, "iset_arr", def_i, &sz);
        sz = sizeof(def_ovp);
        if (nvs_get_blob(h, "ovp_arr", def_ovp, &sz) == ESP_OK && sz == sizeof(def_ovp)) {
            have_ovp_nvs = true;
        }
        sz = sizeof(def_ocp);
        (void)nvs_get_blob(h, "ocp_arr", def_ocp, &sz);
        nvs_close(h);
    }
    espnow_link_set_gpib_addr(s_state.gpib_addr);

    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        const psu_ch_range_t *r = &s_state.profile.ch[i];
        uint32_t ovp_max = r->max_mv + (r->max_mv / 10U); /* +10% OVP headroom (e.g. 22V / 55V) */
        uint32_t ovp_init = have_ovp_nvs ? clamp_u32(def_ovp[i], 1000U, ovp_max) : ovp_max;
        s_state.ch[i] = (psu_ch_telemetry_t){
            .vset_mv   = clamp_u32(def_v[i], r->min_mv, r->max_mv),
            .iset_ma   = clamp_u32(def_i[i], r->min_ma, r->max_ma),
            .ovp_mv    = ovp_init,
            .ocp_en    = def_ocp[i] ? 1 : 0,
            .output_on = 0,
            .reg_mode  = PSU_REG_OFF,
        };
    }

    s_restore_setpoints_pending = true;
    psu_state_tick(0);
}

void psu_state_get_snapshot(psu_system_state_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_state;
    xSemaphoreGive(s_mutex);
}

void psu_state_set_vset(uint8_t ch, uint32_t mv)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const psu_ch_range_t *r = &s_state.profile.ch[ch];
    uint32_t clamped = clamp_u32(mv, r->min_mv, r->max_mv);
    s_state.ch[ch].vset_mv = clamped;
    save_setpoints_nvs();
    xSemaphoreGive(s_mutex);
    espnow_link_send_set(ch, PSU_CMD_FIELD_VSET, clamped, 0, false);
}

void psu_state_set_iset(uint8_t ch, uint32_t ma)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const psu_ch_range_t *r = &s_state.profile.ch[ch];
    uint32_t clamped = clamp_u32(ma, r->min_ma, r->max_ma);
    s_state.ch[ch].iset_ma = clamped;
    save_setpoints_nvs();
    xSemaphoreGive(s_mutex);
    espnow_link_send_set(ch, PSU_CMD_FIELD_ISET, 0, clamped, false);
}

void psu_state_set_ovp(uint8_t ch, uint32_t ovp_mv)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const psu_ch_range_t *r = &s_state.profile.ch[ch];
    uint32_t ovp_max = r->max_mv + (r->max_mv / 10U);
    uint32_t clamped = clamp_u32(ovp_mv, 1000U, ovp_max);
    s_state.ch[ch].ovp_mv = clamped;
    save_setpoints_nvs();
    xSemaphoreGive(s_mutex);
    espnow_link_send_prot(ch, PSU_CMD_FIELD_OVP, clamped, false);
}

void psu_state_set_ocp(uint8_t ch, bool ocp_en)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ch[ch].ocp_en = ocp_en ? 1 : 0;
    save_setpoints_nvs();
    xSemaphoreGive(s_mutex);
    espnow_link_send_prot(ch, PSU_CMD_FIELD_OCP, 0, ocp_en);
}

void psu_state_set_profile(uint8_t model_id, const psu_profile_t *custom_opt)
{
    if (model_id >= PSU_MODEL_COUNT) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (custom_opt) {
        s_state.custom_profile = *custom_opt;
        s_state.custom_profile.model_id = PSU_MODEL_CUSTOM;
        if (s_state.custom_profile.num_channels < 1) s_state.custom_profile.num_channels = 1;
        if (s_state.custom_profile.num_channels > 4) s_state.custom_profile.num_channels = 4;
        for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
            psu_ch_range_t *r = &s_state.custom_profile.ch[i];
            if (r->max_mv < r->min_mv) r->max_mv = r->min_mv;
            if (r->max_ma < r->min_ma) r->max_ma = r->min_ma;
        }
    }
    if (model_id == PSU_MODEL_CUSTOM) {
        s_state.profile = s_state.custom_profile;
    } else {
        psu_model_get_preset(model_id, &s_state.profile);
    }
    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        const psu_ch_range_t *r = &s_state.profile.ch[i];
        s_state.ch[i].vset_mv = clamp_u32(s_state.ch[i].vset_mv, r->min_mv, r->max_mv);
        s_state.ch[i].iset_ma = clamp_u32(s_state.ch[i].iset_ma, r->min_ma, r->max_ma);
    }
    save_profile_nvs();
    save_setpoints_nvs();
    xSemaphoreGive(s_mutex);
}

void psu_state_set_output(uint8_t ch, bool on)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.ch[ch].output_on = on ? 1 : 0;
    if (!on) {
        s_state.ch[ch].vout_mv = 0;
        s_state.ch[ch].iout_ma = 0;
        s_state.ch[ch].reg_mode = PSU_REG_OFF;
    }
    xSemaphoreGive(s_mutex);
    espnow_link_send_set(ch, PSU_CMD_FIELD_OUT, 0, 0, on);
}

void psu_state_toggle_output(uint8_t ch)
{
    if (ch >= PSU_NUM_CHANNELS) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool next = (s_state.ch[ch].output_on == 0);
    s_state.ch[ch].output_on = next ? 1 : 0;
    if (!next) {
        s_state.ch[ch].vout_mv = 0;
        s_state.ch[ch].iout_ma = 0;
        s_state.ch[ch].reg_mode = PSU_REG_OFF;
    }
    xSemaphoreGive(s_mutex);
    espnow_link_send_set(ch, PSU_CMD_FIELD_OUT, 0, 0, next);
}

void psu_state_all_off(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        s_state.ch[i].output_on = 0;
        s_state.ch[i].vout_mv = 0;
        s_state.ch[i].iout_ma = 0;
        s_state.ch[i].reg_mode = PSU_REG_OFF;
    }
    xSemaphoreGive(s_mutex);
    espnow_link_send_all_off();
}

void psu_state_set_watchdog(bool enabled)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.watchdog_enabled = enabled;
    xSemaphoreGive(s_mutex);
    espnow_link_set_watchdog(enabled);
}

void psu_state_set_gpib_addr(uint8_t addr)
{
    if (addr < 1) addr = 1;
    if (addr > 30) addr = 30;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.gpib_addr = addr;
    xSemaphoreGive(s_mutex);

    nvs_handle_t h;
    if (nvs_open("psu_cfg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "gpib_addr", addr);
        nvs_commit(h);
        nvs_close(h);
    }
    espnow_link_set_gpib_addr(addr);
}

void psu_state_apply_telemetry(const psu_pkt_telemetry_t *tel)
{
    if (!tel) return;
    bool do_restore = false;
    uint8_t restore_n = 0;
    uint32_t restore_v[PSU_NUM_CHANNELS]   = {0};
    uint32_t restore_i[PSU_NUM_CHANNELS]   = {0};
    uint32_t restore_ovp[PSU_NUM_CHANNELS] = {0};
    uint8_t  restore_ocp[PSU_NUM_CHANNELS] = {0};

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.fault_flags = tel->fault_flags;
    if (tel->fault_flags & PSU_FAULT_WATCHDOG) {
        s_state.link_state = PSU_LINK_FAILSAFE;
    } else {
        s_state.link_state = PSU_LINK_CONNECTED;
    }

    /* Preserve LCD-managed OVP/OCP settings since telemetry only polls V/I/OUT/STS */
    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        restore_ovp[i] = s_state.ch[i].ovp_mv;
        restore_ocp[i] = s_state.ch[i].ocp_en;
    }

    if (s_restore_setpoints_pending) {
        s_restore_setpoints_pending = false;
        do_restore = true;
        restore_n = s_state.profile.num_channels;
        for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
            restore_v[i] = s_state.ch[i].vset_mv;
            restore_i[i] = s_state.ch[i].iset_ma;
        }
    }

    memcpy(s_state.ch, tel->ch, sizeof(s_state.ch));
    for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
        s_state.ch[i].ovp_mv = restore_ovp[i];
        s_state.ch[i].ocp_en = restore_ocp[i];
    }
    if (do_restore) {
        for (int i = 0; i < restore_n && i < PSU_NUM_CHANNELS; i++) {
            s_state.ch[i].vset_mv = restore_v[i];
            s_state.ch[i].iset_ma = restore_i[i];
            s_state.ch[i].output_on = 0;
            s_state.ch[i].reg_mode = PSU_REG_OFF;
        }
    }
    xSemaphoreGive(s_mutex);

    /* Push saved setpoints & OVP/OCP protection to PSU on first link-up, keeping outputs OFF */
    if (do_restore) {
        for (uint8_t ch = 0; ch < restore_n && ch < PSU_NUM_CHANNELS; ch++) {
            espnow_link_send_set(ch,
                                 PSU_CMD_FIELD_VSET | PSU_CMD_FIELD_ISET | PSU_CMD_FIELD_OUT,
                                 restore_v[ch], restore_i[ch], false);
            espnow_link_send_prot(ch,
                                  PSU_CMD_FIELD_OVP | PSU_CMD_FIELD_OCP,
                                  restore_ovp[ch], restore_ocp[ch] != 0);
        }
    }
}

void psu_state_set_link_lost(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.link_state = PSU_LINK_LOST;
    xSemaphoreGive(s_mutex);
}

void psu_state_set_brightness(uint8_t pct)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.brightness_pct = clamp_u32(pct, 10, 100);
    xSemaphoreGive(s_mutex);
}

/* Piecewise-linear 1S LiPo/Li-Ion state-of-charge curve (mV -> %) */
static uint8_t lipo_mv_to_pct(uint16_t mv)
{
    static const uint16_t tbl_mv[]  = { 3300, 3500, 3650, 3720, 3780, 3840, 3910, 3980, 4060, 4130, 4200 };
    static const uint8_t  tbl_pct[] = {    0,    5,   15,   25,   40,   55,   68,   78,   88,   95,  100 };
    const int n = (int)(sizeof(tbl_mv) / sizeof(tbl_mv[0]));

    if (mv <= tbl_mv[0]) return 0;
    if (mv >= tbl_mv[n - 1]) return 100;

    for (int i = 0; i < n - 1; i++) {
        if (mv <= tbl_mv[i + 1]) {
            uint32_t num = (uint32_t)(mv - tbl_mv[i]) * (tbl_pct[i + 1] - tbl_pct[i]);
            uint32_t den = (uint32_t)(tbl_mv[i + 1] - tbl_mv[i]);
            return (uint8_t)(tbl_pct[i] + num / den);
        }
    }
    return 100;
}

void psu_state_tick(uint16_t battery_mv_sample)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);

    /* Update real battery voltage with smoothing when a fresh sample is provided */
    if (battery_mv_sample > 0) {
        if (battery_mv_sample < 2500) {
            s_state.battery_present = false;
            s_state.battery_mv = battery_mv_sample;
            s_state.battery_pct = 0;
        } else {
            if (!s_state.battery_present || s_state.battery_mv < 2500) {
                s_state.battery_mv = battery_mv_sample;
            } else {
                s_state.battery_mv = (uint16_t)(((uint32_t)s_state.battery_mv * 3U + battery_mv_sample + 2U) / 4U);
            }
            s_state.battery_present = true;
            s_state.battery_pct = lipo_mv_to_pct(s_state.battery_mv);
        }
    }

    if (s_state.link_state == PSU_LINK_DEMO) {
        for (int i = 0; i < PSU_NUM_CHANNELS; i++) {
            psu_ch_telemetry_t *c = &s_state.ch[i];
            if (!c->output_on) {
                c->vout_mv = 0;
                c->iout_ma = 0;
                c->reg_mode = PSU_REG_OFF;
                continue;
            }

            /* Ohm's law simulation with tiny realistic ADC jitter */
            uint32_t r_mohm = s_demo_load_mohm[i];
            uint32_t desired_ma = (r_mohm > 0) ? (uint32_t)((uint64_t)c->vset_mv * 1000ULL / r_mohm) : 0;
            int32_t jitter_v = (int32_t)(esp_random() % 5) - 2; /* -2..+2 mV */
            int32_t jitter_i = (int32_t)(esp_random() % 5) - 2; /* -2..+2 mA */

            if (desired_ma > c->iset_ma) {
                c->reg_mode = PSU_REG_CC;
                c->iout_ma = (uint32_t)((int32_t)c->iset_ma + jitter_i > 0 ? (int32_t)c->iset_ma + jitter_i : 0);
                uint32_t v_cc = (uint32_t)((uint64_t)c->iset_ma * r_mohm / 1000ULL);
                c->vout_mv = (uint32_t)((int32_t)v_cc + jitter_v > 0 ? (int32_t)v_cc + jitter_v : 0);
            } else {
                c->reg_mode = PSU_REG_CV;
                c->vout_mv = (uint32_t)((int32_t)c->vset_mv + jitter_v > 0 ? (int32_t)c->vset_mv + jitter_v : 0);
                c->iout_ma = (uint32_t)((int32_t)desired_ma + jitter_i > 0 ? (int32_t)desired_ma + jitter_i : 0);
            }
        }
    }

    xSemaphoreGive(s_mutex);
}
