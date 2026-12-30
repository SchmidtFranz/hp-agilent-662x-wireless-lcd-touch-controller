/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#include "ui_psu.h"
#include "board_7b.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"

/* Theme palette (Dark Industrial Bench Instrument) */
#define COL_BG_MAIN         lv_color_hex(0x0D1117)
#define COL_BG_PANEL        lv_color_hex(0x161B22)
#define COL_BG_PANEL_ON     lv_color_hex(0x1A2330)
#define COL_BG_INSET        lv_color_hex(0x0B0F14)
#define COL_BG_BTN          lv_color_hex(0x212833)
#define COL_BG_BTN_PR       lv_color_hex(0x2E3847)
#define COL_BORDER          lv_color_hex(0x30363D)
#define COL_TEXT_PRI        lv_color_hex(0xF0F6FC)
#define COL_TEXT_SEC        lv_color_hex(0x8B949E)
#define COL_TEXT_MUTED      lv_color_hex(0x5A6572)

#define COL_GREEN_BG        lv_color_hex(0x1B5E20)
#define COL_GREEN_FG        lv_color_hex(0x69F0AE)
#define COL_AMBER_BG        lv_color_hex(0x663C00)
#define COL_AMBER_FG        lv_color_hex(0xFFD180)
#define COL_RED_BG          lv_color_hex(0xC62828)
#define COL_RED_PR          lv_color_hex(0x8E0000)
#define COL_RED_FG          lv_color_hex(0xFFCDD2)

static const uint32_t CH_ACCENT_HEX[PSU_NUM_CHANNELS] = {
    0xF5A623, /* CH1: Amber */
    0x29B6F6, /* CH2: Cyan */
    0x26A69A, /* CH3: Emerald */
    0xBA68C8, /* CH4: Violet */
};

static const char *CH_RANGE_STR[PSU_NUM_CHANNELS] = {
    "20V / 5A",
    "20V / 5A",
    "50V / 2A",
    "50V / 2A",
};

typedef struct {
    lv_obj_t *cells[7]; /* up to 3 int digits + '.' + 3 frac digits */
    lv_obj_t *unit_lbl;
    uint8_t   int_digits;
    uint8_t   frac_digits;
    char      last_str[8];
} fixed_num_t;

typedef struct {
    lv_obj_t *card;
    lv_obj_t *range_lbl;
    lv_obj_t *mode_badge;
    lv_obj_t *mode_lbl;
    fixed_num_t power_num;
    lv_obj_t *out_btn;
    lv_obj_t *out_btn_lbl;
    fixed_num_t vout_num;
    fixed_num_t iout_num;
    fixed_num_t vset_num;
    fixed_num_t iset_num;
} ch_card_ui_t;

typedef enum {
    EDIT_TARGET_SETPOINT = 0,
    EDIT_TARGET_OVP,
    EDIT_TARGET_CUSTOM_MIN_V,
    EDIT_TARGET_CUSTOM_MAX_V,
    EDIT_TARGET_CUSTOM_MIN_A,
    EDIT_TARGET_CUSTOM_MAX_A,
} edit_target_t;

typedef struct {
    lv_obj_t *title_lbl;
    lv_obj_t *link_badge;
    lv_obj_t *link_lbl;
    lv_obj_t *wdg_btn;
    lv_obj_t *wdg_lbl;
    lv_obj_t *addr_btn_lbl;
    fixed_num_t total_pwr_num;
    lv_obj_t *bright_btn_lbl;
    lv_obj_t *bat_lbl;
    ch_card_ui_t ch[PSU_NUM_CHANNELS];

    /* Setpoint / custom-limit numeric keypad modal */
    lv_obj_t *modal_bg;
    lv_obj_t *modal_title;
    lv_obj_t *modal_value_lbl;
    lv_obj_t *modal_limit_lbl;
    edit_target_t edit_target;
    uint8_t   edit_ch;
    bool      edit_is_current;
    bool      edit_typing;
    char      edit_buf[16];
    int32_t   edit_milli;
    uint32_t  edit_min_milli;
    uint32_t  edit_max_milli;

    /* GPIB address picker modal */
    lv_obj_t *addr_modal_bg;
    lv_obj_t *addr_modal_val;
    uint8_t   edit_addr;

    /* Left-side fold-out menu drawer */
    lv_obj_t *drawer_bg;

    /* OCP / OVP Protection Limits page */
    lv_obj_t *prot_modal_bg;
    lv_obj_t *prot_rows[PSU_NUM_CHANNELS];
    lv_obj_t *prot_ovp_lbl[PSU_NUM_CHANNELS];
    lv_obj_t *prot_ocp_btn[PSU_NUM_CHANNELS];
    lv_obj_t *prot_ocp_lbl[PSU_NUM_CHANNELS];
    lv_obj_t *prot_sts_lbl[PSU_NUM_CHANNELS];

    /* PSU model selector + Custom config modal */
    lv_obj_t *menu_modal_bg;
    lv_obj_t *menu_model_btns[PSU_MODEL_COUNT];
    lv_obj_t *menu_preset_panel;
    lv_obj_t *menu_preset_title;
    lv_obj_t *menu_preset_desc;
    lv_obj_t *menu_custom_panel;
    lv_obj_t *menu_out_cnt_btns[PSU_NUM_CHANNELS];
    lv_obj_t *menu_custom_rows[PSU_NUM_CHANNELS];
    lv_obj_t *menu_custom_val_lbl[PSU_NUM_CHANNELS][4]; /* 0=minV, 1=maxV, 2=minA, 3=maxA */
    uint8_t       menu_sel_model;
    psu_profile_t menu_custom_draft;
} ui_ctx_t;

static ui_ctx_t s_ui;

/* ---------- Formatting helpers ---------- */

static void fmt_milli(char *dst, size_t sz, uint32_t milli, int decimals)
{
    uint32_t whole = milli / 1000;
    uint32_t frac  = milli % 1000;
    if (decimals == 3) {
        snprintf(dst, sz, "%lu.%03lu", (unsigned long)whole, (unsigned long)frac);
    } else {
        snprintf(dst, sz, "%lu.%02lu", (unsigned long)whole, (unsigned long)(frac / 10));
    }
}

/* Fixed-position tabular numeric display: every digit + '.' + unit has a dedicated
 * fixed X slot so proportional digits (1 vs 8) and 5.000 vs 20.000 never shift. */
static void fixed_num_create(fixed_num_t *fn, lv_obj_t *parent,
                             int x, int y, int digit_w, int dot_w, int unit_gap,
                             uint8_t int_digits, uint8_t frac_digits,
                             const lv_font_t *font, lv_color_t col, const char *unit)
{
    memset(fn, 0, sizeof(*fn));
    fn->int_digits = int_digits;
    fn->frac_digits = frac_digits;

    int cur_x = x;
    uint8_t total_cells = (uint8_t)(int_digits + 1 + frac_digits);
    for (uint8_t i = 0; i < total_cells; i++) {
        bool is_dot = (i == int_digits);
        int w = is_dot ? dot_w : digit_w;
        lv_obj_t *lbl = lv_label_create(parent);
        lv_obj_set_style_text_font(lbl, font, 0);
        lv_obj_set_style_text_color(lbl, col, 0);
        lv_obj_set_width(lbl, w);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lbl, cur_x, y);
        lv_label_set_text(lbl, is_dot ? "." : " ");
        fn->cells[i] = lbl;
        fn->last_str[i] = is_dot ? '.' : ' ';
        cur_x += w;
    }

    fn->unit_lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(fn->unit_lbl, font, 0);
    lv_obj_set_style_text_color(fn->unit_lbl, col, 0);
    lv_obj_set_pos(fn->unit_lbl, cur_x + unit_gap, y);
    lv_label_set_text(fn->unit_lbl, unit);
}

static void fixed_num_set_color(fixed_num_t *fn, lv_color_t col)
{
    uint8_t total_cells = (uint8_t)(fn->int_digits + 1 + fn->frac_digits);
    for (uint8_t i = 0; i < total_cells; i++) {
        if (fn->cells[i]) {
            lv_obj_set_style_text_color(fn->cells[i], col, 0);
        }
    }
    if (fn->unit_lbl) {
        lv_obj_set_style_text_color(fn->unit_lbl, col, 0);
    }
}

static void fixed_num_set_milli(fixed_num_t *fn, uint32_t milli)
{
    uint32_t whole = milli / 1000U;
    uint32_t frac  = milli % 1000U;

    char s[8];
    uint8_t total_cells = (uint8_t)(fn->int_digits + 1 + fn->frac_digits);

    /* Right-justify integer part into int_digits slots (space-padded on the left) */
    uint32_t v = whole;
    for (int i = (int)fn->int_digits - 1; i >= 0; i--) {
        if (i == (int)fn->int_digits - 1 || v > 0) {
            s[i] = (char)('0' + (v % 10U));
            v /= 10U;
        } else {
            s[i] = ' ';
        }
    }
    s[fn->int_digits] = '.';

    uint32_t fv = (fn->frac_digits == 3) ? frac :
                  (fn->frac_digits == 2) ? (frac / 10U) : (frac / 100U);
    for (int i = (int)fn->frac_digits - 1; i >= 0; i--) {
        s[fn->int_digits + 1 + i] = (char)('0' + (fv % 10U));
        fv /= 10U;
    }

    for (uint8_t i = 0; i < total_cells; i++) {
        if (fn->last_str[i] != s[i]) {
            fn->last_str[i] = s[i];
            char tmp[2] = { s[i], '\0' };
            lv_label_set_text(fn->cells[i], tmp);
        }
    }
}

/* ---------- Modal Setpoint Editor ---------- */

static void modal_update_display(void)
{
    char buf[32];
    const char *unit = s_ui.edit_is_current ? "A" : "V";
    if (s_ui.edit_typing) {
        snprintf(buf, sizeof(buf), "%s %s", s_ui.edit_buf[0] ? s_ui.edit_buf : "0", unit);
    } else {
        char num[16];
        fmt_milli(num, sizeof(num), (uint32_t)s_ui.edit_milli, 3);
        snprintf(buf, sizeof(buf), "%s %s", num, unit);
    }
    lv_label_set_text(s_ui.modal_value_lbl, buf);
}

static void menu_modal_refresh(void);
static void prot_modal_refresh(void);

static int32_t modal_parse_current_milli(void)
{
    if (!s_ui.edit_typing) {
        return s_ui.edit_milli;
    }
    double val = atof(s_ui.edit_buf);
    if (val < 0.0) val = 0.0;
    int32_t m = (int32_t)(val * 1000.0 + 0.5);
    if (m < (int32_t)s_ui.edit_min_milli) m = (int32_t)s_ui.edit_min_milli;
    if (m > (int32_t)s_ui.edit_max_milli) m = (int32_t)s_ui.edit_max_milli;
    return m;
}

static void modal_open_generic(edit_target_t target, uint8_t ch, bool is_current,
                               uint32_t cur_milli, uint32_t min_milli, uint32_t max_milli,
                               const char *title_txt)
{
    s_ui.edit_target     = target;
    s_ui.edit_ch         = ch;
    s_ui.edit_is_current = is_current;
    s_ui.edit_typing     = false;
    s_ui.edit_buf[0]     = '\0';
    s_ui.edit_milli      = (int32_t)cur_milli;
    s_ui.edit_min_milli  = min_milli;
    s_ui.edit_max_milli  = max_milli;

    lv_label_set_text(s_ui.modal_title, title_txt);
    lv_obj_set_style_text_color(s_ui.modal_title, lv_color_hex(CH_ACCENT_HEX[ch]), 0);

    char lim[48];
    snprintf(lim, sizeof(lim), "Allowed range: %lu.%02lu - %lu.%02lu %s",
             (unsigned long)(min_milli / 1000), (unsigned long)((min_milli % 1000) / 10),
             (unsigned long)(max_milli / 1000), (unsigned long)((max_milli % 1000) / 10),
             is_current ? "A" : "V");
    lv_label_set_text(s_ui.modal_limit_lbl, lim);

    modal_update_display();
    lv_obj_remove_flag(s_ui.modal_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.modal_bg);
}

static void modal_open(uint8_t ch, bool is_current)
{
    psu_system_state_t st;
    psu_state_get_snapshot(&st);

    const psu_ch_range_t *r = &st.profile.ch[ch];
    uint32_t cur = is_current ? st.ch[ch].iset_ma : st.ch[ch].vset_mv;
    uint32_t lo  = is_current ? r->min_ma : r->min_mv;
    uint32_t hi  = is_current ? r->max_ma : r->max_mv;

    char title[48];
    snprintf(title, sizeof(title), "CH %u - %s SETPOINT",
             ch + 1, is_current ? "CURRENT LIMIT" : "VOLTAGE");
    modal_open_generic(EDIT_TARGET_SETPOINT, ch, is_current, cur, lo, hi, title);
}

static void modal_close(void)
{
    lv_obj_add_flag(s_ui.modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void on_modal_step_click(lv_event_t *e)
{
    int32_t delta = (int32_t)(intptr_t)lv_event_get_user_data(e);
    int32_t cur = modal_parse_current_milli();
    s_ui.edit_typing = false;
    s_ui.edit_buf[0] = '\0';

    cur += delta;
    if (cur < (int32_t)s_ui.edit_min_milli) cur = (int32_t)s_ui.edit_min_milli;
    if (cur > (int32_t)s_ui.edit_max_milli) cur = (int32_t)s_ui.edit_max_milli;
    s_ui.edit_milli = cur;
    modal_update_display();
}

static void on_modal_keypad_click(lv_event_t *e)
{
    const char *key = (const char *)lv_event_get_user_data(e);
    if (strcmp(key, "CLR") == 0) {
        s_ui.edit_typing = true;
        s_ui.edit_buf[0] = '\0';
        s_ui.edit_milli = 0;
    } else if (strcmp(key, "BS") == 0) {
        if (!s_ui.edit_typing) {
            s_ui.edit_typing = true;
            s_ui.edit_buf[0] = '\0';
        } else {
            size_t len = strlen(s_ui.edit_buf);
            if (len > 0) s_ui.edit_buf[len - 1] = '\0';
        }
    } else {
        if (!s_ui.edit_typing) {
            s_ui.edit_typing = true;
            s_ui.edit_buf[0] = '\0';
        }
        size_t len = strlen(s_ui.edit_buf);
        if (key[0] == '.' && strchr(s_ui.edit_buf, '.') != NULL) {
            return;
        }
        if (len < 7) {
            if (key[0] == '.' && len == 0) {
                strcpy(s_ui.edit_buf, "0.");
            } else {
                s_ui.edit_buf[len] = key[0];
                s_ui.edit_buf[len + 1] = '\0';
            }
        }
    }
    modal_update_display();
}

static void on_modal_apply_click(lv_event_t *e)
{
    (void)e;
    uint32_t val = (uint32_t)modal_parse_current_milli();
    uint8_t ch = s_ui.edit_ch;

    switch (s_ui.edit_target) {
        case EDIT_TARGET_SETPOINT:
            if (s_ui.edit_is_current) {
                psu_state_set_iset(ch, val);
            } else {
                psu_state_set_vset(ch, val);
            }
            break;
        case EDIT_TARGET_OVP:
            psu_state_set_ovp(ch, val);
            prot_modal_refresh();
            break;
        case EDIT_TARGET_CUSTOM_MIN_V:
            s_ui.menu_custom_draft.ch[ch].min_mv = val;
            if (s_ui.menu_custom_draft.ch[ch].max_mv < val) s_ui.menu_custom_draft.ch[ch].max_mv = val;
            menu_modal_refresh();
            break;
        case EDIT_TARGET_CUSTOM_MAX_V:
            s_ui.menu_custom_draft.ch[ch].max_mv = val;
            if (s_ui.menu_custom_draft.ch[ch].min_mv > val) s_ui.menu_custom_draft.ch[ch].min_mv = val;
            menu_modal_refresh();
            break;
        case EDIT_TARGET_CUSTOM_MIN_A:
            s_ui.menu_custom_draft.ch[ch].min_ma = val;
            if (s_ui.menu_custom_draft.ch[ch].max_ma < val) s_ui.menu_custom_draft.ch[ch].max_ma = val;
            menu_modal_refresh();
            break;
        case EDIT_TARGET_CUSTOM_MAX_A:
            s_ui.menu_custom_draft.ch[ch].max_ma = val;
            if (s_ui.menu_custom_draft.ch[ch].min_ma > val) s_ui.menu_custom_draft.ch[ch].min_ma = val;
            menu_modal_refresh();
            break;
    }
    modal_close();
}

static void on_modal_cancel_click(lv_event_t *e)
{
    (void)e;
    modal_close();
}

static void create_setpoint_modal(lv_obj_t *parent)
{
    s_ui.modal_bg = lv_obj_create(parent);
    lv_obj_set_size(s_ui.modal_bg, BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    lv_obj_set_pos(s_ui.modal_bg, 0, 0);
    lv_obj_set_style_bg_color(s_ui.modal_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.modal_bg, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_ui.modal_bg, 0, 0);
    lv_obj_set_style_radius(s_ui.modal_bg, 0, 0);
    lv_obj_remove_flag(s_ui.modal_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.modal_bg, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *box = lv_obj_create(s_ui.modal_bg);
    lv_obj_set_size(box, 580, 470);
    lv_obj_center(box);
    lv_obj_set_style_bg_color(box, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(box, COL_BORDER, 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_all(box, 18, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    /* Title & limit */
    s_ui.modal_title = lv_label_create(box);
    lv_obj_set_style_text_font(s_ui.modal_title, &lv_font_montserrat_20, 0);
    lv_obj_align(s_ui.modal_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_ui.modal_limit_lbl = lv_label_create(box);
    lv_obj_set_style_text_font(s_ui.modal_limit_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ui.modal_limit_lbl, COL_TEXT_SEC, 0);
    lv_obj_align(s_ui.modal_limit_lbl, LV_ALIGN_TOP_RIGHT, 0, 4);

    /* Value display inset */
    lv_obj_t *disp = lv_obj_create(box);
    lv_obj_set_size(disp, 540, 66);
    lv_obj_align(disp, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_set_style_bg_color(disp, COL_BG_INSET, 0);
    lv_obj_set_style_border_color(disp, COL_BORDER, 0);
    lv_obj_set_style_border_width(disp, 1, 0);
    lv_obj_set_style_radius(disp, 10, 0);
    lv_obj_remove_flag(disp, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.modal_value_lbl = lv_label_create(disp);
    lv_obj_set_style_text_font(s_ui.modal_value_lbl, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.modal_value_lbl, COL_TEXT_PRI, 0);
    lv_obj_center(s_ui.modal_value_lbl);

    /* Step adjustment buttons row */
    static const char *step_labels[6] = { "-1.0", "-0.1", "-0.01", "+0.01", "+0.1", "+1.0" };
    static const int32_t step_deltas[6] = { -1000, -100, -10, +10, +100, +1000 };

    for (int i = 0; i < 6; i++) {
        lv_obj_t *b = lv_button_create(box);
        lv_obj_set_size(b, 84, 46);
        lv_obj_set_pos(b, i * 91, 112);
        lv_obj_set_ext_click_area(b, 4);
        lv_obj_set_style_bg_color(b, COL_BG_BTN, 0);
        lv_obj_set_style_bg_color(b, COL_BG_BTN_PR, LV_STATE_PRESSED);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_add_event_cb(b, on_modal_step_click, LV_EVENT_CLICKED, (void *)(intptr_t)step_deltas[i]);

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, step_labels[i]);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(l, (i < 3) ? COL_AMBER_FG : COL_GREEN_FG, 0);
        lv_obj_center(l);
    }

    /* Numeric keypad (left 3 columns x 4 rows) */
    static const char *keys[4][3] = {
        { "7", "8", "9" },
        { "4", "5", "6" },
        { "1", "2", "3" },
        { ".", "0", "BS" },
    };

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) {
            lv_obj_t *b = lv_button_create(box);
            lv_obj_set_size(b, 112, 58);
            lv_obj_set_pos(b, c * 120, 174 + r * 66);
            lv_obj_set_ext_click_area(b, 4);
            lv_obj_set_style_bg_color(b, COL_BG_BTN, 0);
            lv_obj_set_style_bg_color(b, COL_BG_BTN_PR, LV_STATE_PRESSED);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_add_event_cb(b, on_modal_keypad_click, LV_EVENT_CLICKED, (void *)keys[r][c]);

            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, strcmp(keys[r][c], "BS") == 0 ? LV_SYMBOL_BACKSPACE : keys[r][c]);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
            lv_obj_set_style_text_color(l, COL_TEXT_PRI, 0);
            lv_obj_center(l);
        }
    }

    /* Right action column: CLR, CANCEL, APPLY */
    lv_obj_t *btn_clr = lv_button_create(box);
    lv_obj_set_size(btn_clr, 172, 58);
    lv_obj_set_pos(btn_clr, 368, 174);
    lv_obj_set_style_bg_color(btn_clr, COL_BG_BTN, 0);
    lv_obj_set_style_radius(btn_clr, 10, 0);
    lv_obj_add_event_cb(btn_clr, on_modal_keypad_click, LV_EVENT_CLICKED, (void *)"CLR");
    lv_obj_t *l_clr = lv_label_create(btn_clr);
    lv_label_set_text(l_clr, "CLEAR");
    lv_obj_set_style_text_font(l_clr, &lv_font_montserrat_20, 0);
    lv_obj_center(l_clr);

    lv_obj_t *btn_cancel = lv_button_create(box);
    lv_obj_set_size(btn_cancel, 172, 74);
    lv_obj_set_pos(btn_cancel, 368, 248);
    lv_obj_set_style_bg_color(btn_cancel, lv_color_hex(0x374151), 0);
    lv_obj_set_style_radius(btn_cancel, 10, 0);
    lv_obj_add_event_cb(btn_cancel, on_modal_cancel_click, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l_can = lv_label_create(btn_cancel);
    lv_label_set_text(l_can, "CANCEL");
    lv_obj_set_style_text_font(l_can, &lv_font_montserrat_20, 0);
    lv_obj_center(l_can);

    lv_obj_t *btn_apply = lv_button_create(box);
    lv_obj_set_size(btn_apply, 172, 92);
    lv_obj_set_pos(btn_apply, 368, 338);
    lv_obj_set_style_bg_color(btn_apply, lv_color_hex(0x2E7D32), 0);
    lv_obj_set_style_bg_color(btn_apply, lv_color_hex(0x1B5E20), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_apply, 10, 0);
    lv_obj_add_event_cb(btn_apply, on_modal_apply_click, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l_app = lv_label_create(btn_apply);
    lv_label_set_text(l_app, LV_SYMBOL_OK "  APPLY");
    lv_obj_set_style_text_font(l_app, &lv_font_montserrat_24, 0);
    lv_obj_center(l_app);
}

/* ---------- Main Screen Callbacks ---------- */

static void on_all_off_click(lv_event_t *e)
{
    (void)e;
    psu_state_all_off();
}

static void on_ch_out_toggle(lv_event_t *e)
{
    uint8_t ch = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    psu_state_toggle_output(ch);
}

static void on_ch_vset_click(lv_event_t *e)
{
    uint8_t ch = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    modal_open(ch, false);
}

static void on_ch_iset_click(lv_event_t *e)
{
    uint8_t ch = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    modal_open(ch, true);
}

static void on_wdg_toggle(lv_event_t *e)
{
    (void)e;
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    psu_state_set_watchdog(!st.watchdog_enabled);
}

static void on_brightness_cycle(lv_event_t *e)
{
    (void)e;
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    uint8_t next = (st.brightness_pct >= 100) ? 20 : (uint8_t)(st.brightness_pct + 20);
    if (next > 100) next = 100;
    psu_state_set_brightness(next);
    board_7b_set_backlight(next);
}

/* ---------- GPIB Address Modal ---------- */

static void addr_modal_refresh(void)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%u", s_ui.edit_addr);
    lv_label_set_text(s_ui.addr_modal_val, buf);
}

static void on_addr_open(lv_event_t *e)
{
    (void)e;
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    s_ui.edit_addr = st.gpib_addr;
    addr_modal_refresh();
    lv_obj_remove_flag(s_ui.addr_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void on_addr_step(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)s_ui.edit_addr + delta;
    if (v < 1) v = 1;
    if (v > 30) v = 30;
    s_ui.edit_addr = (uint8_t)v;
    addr_modal_refresh();
}

static void on_addr_apply(lv_event_t *e)
{
    (void)e;
    psu_state_set_gpib_addr(s_ui.edit_addr);
    lv_obj_add_flag(s_ui.addr_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void on_addr_cancel(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.addr_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void create_addr_modal(lv_obj_t *parent)
{
    s_ui.addr_modal_bg = lv_obj_create(parent);
    lv_obj_set_size(s_ui.addr_modal_bg, BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    lv_obj_set_pos(s_ui.addr_modal_bg, 0, 0);
    lv_obj_set_style_bg_color(s_ui.addr_modal_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.addr_modal_bg, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_ui.addr_modal_bg, 0, 0);
    lv_obj_set_style_radius(s_ui.addr_modal_bg, 0, 0);
    lv_obj_remove_flag(s_ui.addr_modal_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.addr_modal_bg, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *box = lv_obj_create(s_ui.addr_modal_bg);
    lv_obj_set_size(box, 420, 270);
    lv_obj_center(box);
    lv_obj_set_style_bg_color(box, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(box, COL_BORDER, 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_all(box, 20, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(box);
    lv_label_set_text(title, "GPIB ADDRESS (1-30)");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(title, COL_TEXT_PRI, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t *btn_m5 = lv_button_create(box);
    lv_obj_set_size(btn_m5, 64, 58);
    lv_obj_set_pos(btn_m5, 6, 56);
    lv_obj_set_style_bg_color(btn_m5, COL_BG_BTN, 0);
    lv_obj_add_event_cb(btn_m5, on_addr_step, LV_EVENT_CLICKED, (void *)(intptr_t)-5);
    lv_obj_t *lm5 = lv_label_create(btn_m5);
    lv_label_set_text(lm5, "-5");
    lv_obj_set_style_text_font(lm5, &lv_font_montserrat_20, 0);
    lv_obj_center(lm5);

    lv_obj_t *btn_m1 = lv_button_create(box);
    lv_obj_set_size(btn_m1, 64, 58);
    lv_obj_set_pos(btn_m1, 78, 56);
    lv_obj_set_style_bg_color(btn_m1, COL_BG_BTN, 0);
    lv_obj_add_event_cb(btn_m1, on_addr_step, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_t *lm1 = lv_label_create(btn_m1);
    lv_label_set_text(lm1, "-1");
    lv_obj_set_style_text_font(lm1, &lv_font_montserrat_20, 0);
    lv_obj_center(lm1);

    lv_obj_t *val_box = lv_obj_create(box);
    lv_obj_set_size(val_box, 92, 64);
    lv_obj_set_pos(val_box, 150, 53);
    lv_obj_set_style_bg_color(val_box, COL_BG_INSET, 0);
    lv_obj_set_style_border_color(val_box, COL_BORDER, 0);
    lv_obj_set_style_border_width(val_box, 1, 0);
    lv_obj_set_style_radius(val_box, 10, 0);
    lv_obj_remove_flag(val_box, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.addr_modal_val = lv_label_create(val_box);
    lv_label_set_text(s_ui.addr_modal_val, "1");
    lv_obj_set_style_text_font(s_ui.addr_modal_val, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.addr_modal_val, COL_TEXT_PRI, 0);
    lv_obj_center(s_ui.addr_modal_val);

    lv_obj_t *btn_p1 = lv_button_create(box);
    lv_obj_set_size(btn_p1, 64, 58);
    lv_obj_set_pos(btn_p1, 250, 56);
    lv_obj_set_style_bg_color(btn_p1, COL_BG_BTN, 0);
    lv_obj_add_event_cb(btn_p1, on_addr_step, LV_EVENT_CLICKED, (void *)(intptr_t)+1);
    lv_obj_t *lp1 = lv_label_create(btn_p1);
    lv_label_set_text(lp1, "+1");
    lv_obj_set_style_text_font(lp1, &lv_font_montserrat_20, 0);
    lv_obj_center(lp1);

    lv_obj_t *btn_p5 = lv_button_create(box);
    lv_obj_set_size(btn_p5, 64, 58);
    lv_obj_set_pos(btn_p5, 322, 56);
    lv_obj_set_style_bg_color(btn_p5, COL_BG_BTN, 0);
    lv_obj_add_event_cb(btn_p5, on_addr_step, LV_EVENT_CLICKED, (void *)(intptr_t)+5);
    lv_obj_t *lp5 = lv_label_create(btn_p5);
    lv_label_set_text(lp5, "+5");
    lv_obj_set_style_text_font(lp5, &lv_font_montserrat_20, 0);
    lv_obj_center(lp5);

    lv_obj_t *btn_cancel = lv_button_create(box);
    lv_obj_set_size(btn_cancel, 175, 58);
    lv_obj_set_pos(btn_cancel, 8, 160);
    lv_obj_set_style_bg_color(btn_cancel, lv_color_hex(0x374151), 0);
    lv_obj_add_event_cb(btn_cancel, on_addr_cancel, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lc = lv_label_create(btn_cancel);
    lv_label_set_text(lc, "CANCEL");
    lv_obj_set_style_text_font(lc, &lv_font_montserrat_20, 0);
    lv_obj_center(lc);

    lv_obj_t *btn_ok = lv_button_create(box);
    lv_obj_set_size(btn_ok, 175, 58);
    lv_obj_set_pos(btn_ok, 200, 160);
    lv_obj_set_style_bg_color(btn_ok, lv_color_hex(0x2E7D32), 0);
    lv_obj_add_event_cb(btn_ok, on_addr_apply, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lo = lv_label_create(btn_ok);
    lv_label_set_text(lo, LV_SYMBOL_OK "  SAVE");
    lv_obj_set_style_text_font(lo, &lv_font_montserrat_20, 0);
    lv_obj_center(lo);
}

/* ---------- Left Fold-Out Drawer & OCP / OVP Limits Page ---------- */

static void on_drawer_toggle(lv_event_t *e)
{
    (void)e;
    if (lv_obj_has_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_ui.drawer_bg);
    } else {
        lv_obj_add_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_drawer_close(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
}

static void prot_modal_refresh(void)
{
    psu_system_state_t st;
    psu_state_get_snapshot(&st);

    char buf[24];
    for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
        if (ch < st.profile.num_channels) {
            lv_obj_remove_flag(s_ui.prot_rows[ch], LV_OBJ_FLAG_HIDDEN);

            char num[16];
            fmt_milli(num, sizeof(num), st.ch[ch].ovp_mv, 2);
            snprintf(buf, sizeof(buf), "%s V", num);
            lv_label_set_text(s_ui.prot_ovp_lbl[ch], buf);

            bool ocp = (st.ch[ch].ocp_en != 0);
            lv_obj_set_style_bg_color(s_ui.prot_ocp_btn[ch],
                ocp ? COL_AMBER_BG : lv_color_hex(0x2D333B), 0);
            lv_obj_set_style_text_color(s_ui.prot_ocp_lbl[ch],
                ocp ? COL_AMBER_FG : COL_TEXT_SEC, 0);
            lv_label_set_text(s_ui.prot_ocp_lbl[ch], ocp ? "OCP: ON" : "OCP: OFF");

            if (st.ch[ch].reg_mode == PSU_REG_OVP) {
                lv_label_set_text(s_ui.prot_sts_lbl[ch], "OVP TRIP");
                lv_obj_set_style_text_color(s_ui.prot_sts_lbl[ch], COL_RED_FG, 0);
            } else if (st.ch[ch].reg_mode == PSU_REG_OCP) {
                lv_label_set_text(s_ui.prot_sts_lbl[ch], "OCP TRIP");
                lv_obj_set_style_text_color(s_ui.prot_sts_lbl[ch], COL_RED_FG, 0);
            } else {
                lv_label_set_text(s_ui.prot_sts_lbl[ch], "OK");
                lv_obj_set_style_text_color(s_ui.prot_sts_lbl[ch], COL_GREEN_FG, 0);
            }
        } else {
            lv_obj_add_flag(s_ui.prot_rows[ch], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void on_prot_open(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
    prot_modal_refresh();
    lv_obj_remove_flag(s_ui.prot_modal_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.prot_modal_bg);
}

static void on_prot_close(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.prot_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void on_prot_ovp_click(lv_event_t *e)
{
    uint8_t ch = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    const psu_ch_range_t *r = &st.profile.ch[ch];
    uint32_t ovp_max = r->max_mv + (r->max_mv / 10U);

    char title[48];
    snprintf(title, sizeof(title), "CH %u - OVP TRIP LIMIT", ch + 1);
    modal_open_generic(EDIT_TARGET_OVP, ch, false, st.ch[ch].ovp_mv, 1000U, ovp_max, title);
}

static void on_prot_ocp_toggle(lv_event_t *e)
{
    uint8_t ch = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    psu_state_set_ocp(ch, st.ch[ch].ocp_en == 0);
    prot_modal_refresh();
}

static void create_prot_modal(lv_obj_t *parent)
{
    s_ui.prot_modal_bg = lv_obj_create(parent);
    lv_obj_set_size(s_ui.prot_modal_bg, BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    lv_obj_set_pos(s_ui.prot_modal_bg, 0, 0);
    lv_obj_set_style_bg_color(s_ui.prot_modal_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.prot_modal_bg, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_ui.prot_modal_bg, 0, 0);
    lv_obj_set_style_radius(s_ui.prot_modal_bg, 0, 0);
    lv_obj_remove_flag(s_ui.prot_modal_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.prot_modal_bg, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *box = lv_obj_create(s_ui.prot_modal_bg);
    lv_obj_set_size(box, 760, 480);
    lv_obj_center(box);
    lv_obj_set_style_bg_color(box, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(box, COL_BORDER, 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_all(box, 20, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_label_create(box);
    lv_label_set_text(hdr, "OCP / OVP PROTECTION LIMITS");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hdr, COL_TEXT_PRI, 0);
    lv_obj_set_pos(hdr, 0, 0);

    lv_obj_t *sub = lv_label_create(box);
    lv_label_set_text(sub, "OVP = Over-Voltage Trip (V)   |   OCP = Shut OFF when hitting ISET   (Saved to NVS)");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, COL_TEXT_SEC, 0);
    lv_obj_set_pos(sub, 0, 30);

    /* Column headers */
    lv_obj_t *h1 = lv_label_create(box);
    lv_label_set_text(h1, "CHANNEL");
    lv_obj_set_style_text_font(h1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(h1, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(h1, 10, 64);

    lv_obj_t *h2 = lv_label_create(box);
    lv_label_set_text(h2, "OVP LIMIT");
    lv_obj_set_style_text_font(h2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(h2, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(h2, 165, 64);

    lv_obj_t *h3 = lv_label_create(box);
    lv_label_set_text(h3, "OCP PROTECTION");
    lv_obj_set_style_text_font(h3, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(h3, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(h3, 395, 64);

    lv_obj_t *h4 = lv_label_create(box);
    lv_label_set_text(h4, "STATUS");
    lv_obj_set_style_text_font(h4, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(h4, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(h4, 615, 64);

    for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
        lv_obj_t *row = lv_obj_create(box);
        lv_obj_set_size(row, 716, 64);
        lv_obj_set_pos(row, 0, 90 + ch * 72);
        lv_obj_set_style_bg_color(row, COL_BG_INSET, 0);
        lv_obj_set_style_border_color(row, COL_BORDER, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        s_ui.prot_rows[ch] = row;

        char clbl[12];
        snprintf(clbl, sizeof(clbl), "CH %u", ch + 1);
        lv_obj_t *rl = lv_label_create(row);
        lv_label_set_text(rl, clbl);
        lv_obj_set_style_text_font(rl, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(rl, lv_color_hex(CH_ACCENT_HEX[ch]), 0);
        lv_obj_set_pos(rl, 18, 17);

        /* OVP Limit tappable button */
        lv_obj_t *ovp_btn = lv_button_create(row);
        lv_obj_set_size(ovp_btn, 180, 46);
        lv_obj_set_pos(ovp_btn, 150, 9);
        lv_obj_set_ext_click_area(ovp_btn, 6);
        lv_obj_set_style_bg_color(ovp_btn, COL_BG_BTN, 0);
        lv_obj_set_style_bg_color(ovp_btn, COL_BG_BTN_PR, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(ovp_btn, COL_BORDER, 0);
        lv_obj_set_style_border_width(ovp_btn, 1, 0);
        lv_obj_set_style_radius(ovp_btn, 8, 0);
        lv_obj_add_event_cb(ovp_btn, on_prot_ovp_click, LV_EVENT_CLICKED, (void *)(uintptr_t)ch);

        s_ui.prot_ovp_lbl[ch] = lv_label_create(ovp_btn);
        lv_label_set_text(s_ui.prot_ovp_lbl[ch], "22.00 V");
        lv_obj_set_style_text_font(s_ui.prot_ovp_lbl[ch], &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(s_ui.prot_ovp_lbl[ch], COL_TEXT_PRI, 0);
        lv_obj_center(s_ui.prot_ovp_lbl[ch]);

        /* OCP Enable/Disable toggle button */
        lv_obj_t *ocp_btn = lv_button_create(row);
        lv_obj_set_size(ocp_btn, 176, 46);
        lv_obj_set_pos(ocp_btn, 380, 9);
        lv_obj_set_ext_click_area(ocp_btn, 6);
        lv_obj_set_style_radius(ocp_btn, 8, 0);
        lv_obj_add_event_cb(ocp_btn, on_prot_ocp_toggle, LV_EVENT_CLICKED, (void *)(uintptr_t)ch);
        s_ui.prot_ocp_btn[ch] = ocp_btn;

        s_ui.prot_ocp_lbl[ch] = lv_label_create(ocp_btn);
        lv_label_set_text(s_ui.prot_ocp_lbl[ch], "OCP: OFF");
        lv_obj_set_style_text_font(s_ui.prot_ocp_lbl[ch], &lv_font_montserrat_18, 0);
        lv_obj_center(s_ui.prot_ocp_lbl[ch]);

        /* Live status label */
        s_ui.prot_sts_lbl[ch] = lv_label_create(row);
        lv_label_set_text(s_ui.prot_sts_lbl[ch], "OK");
        lv_obj_set_style_text_font(s_ui.prot_sts_lbl[ch], &lv_font_montserrat_18, 0);
        lv_obj_set_style_text_color(s_ui.prot_sts_lbl[ch], COL_GREEN_FG, 0);
        lv_obj_set_pos(s_ui.prot_sts_lbl[ch], 605, 20);
    }

    lv_obj_t *btn_done = lv_button_create(box);
    lv_obj_set_size(btn_done, 180, 52);
    lv_obj_align(btn_done, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_set_ext_click_area(btn_done, 6);
    lv_obj_set_style_bg_color(btn_done, lv_color_hex(0x2E7D32), 0);
    lv_obj_set_style_radius(btn_done, 10, 0);
    lv_obj_add_event_cb(btn_done, on_prot_close, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ld = lv_label_create(btn_done);
    lv_label_set_text(ld, LV_SYMBOL_OK "  DONE");
    lv_obj_set_style_text_font(ld, &lv_font_montserrat_20, 0);
    lv_obj_center(ld);
}

static void on_menu_open(lv_event_t *e);

static void create_nav_drawer(lv_obj_t *parent)
{
    /* Fullscreen dim backdrop below top bar; tapping outside closes the drawer */
    s_ui.drawer_bg = lv_obj_create(parent);
    lv_obj_set_size(s_ui.drawer_bg, BOARD_LCD_H_RES, BOARD_LCD_V_RES - 58);
    lv_obj_set_pos(s_ui.drawer_bg, 0, 58);
    lv_obj_set_style_bg_color(s_ui.drawer_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.drawer_bg, LV_OPA_50, 0);
    lv_obj_set_style_border_width(s_ui.drawer_bg, 0, 0);
    lv_obj_set_style_radius(s_ui.drawer_bg, 0, 0);
    lv_obj_set_style_pad_all(s_ui.drawer_bg, 0, 0);
    lv_obj_remove_flag(s_ui.drawer_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_ui.drawer_bg, on_drawer_close, LV_EVENT_CLICKED, NULL);

    /* Left fold-out tab panel */
    lv_obj_t *panel = lv_obj_create(s_ui.drawer_bg);
    lv_obj_set_size(panel, 280, BOARD_LCD_V_RES - 58);
    lv_obj_set_pos(panel, 0, 0);
    lv_obj_set_style_bg_color(panel, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(panel, COL_BORDER, 0);
    lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, 16, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_label_create(panel);
    lv_label_set_text(hdr, "MENU");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hdr, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(hdr, 6, 4);

    /* Tab 1: OCP / OVP Limits */
    lv_obj_t *btn_prot = lv_button_create(panel);
    lv_obj_set_size(btn_prot, 244, 62);
    lv_obj_set_pos(btn_prot, 0, 38);
    lv_obj_set_ext_click_area(btn_prot, 4);
    lv_obj_set_style_bg_color(btn_prot, COL_BG_BTN, 0);
    lv_obj_set_style_bg_color(btn_prot, COL_BG_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn_prot, COL_BORDER, 0);
    lv_obj_set_style_border_width(btn_prot, 1, 0);
    lv_obj_set_style_radius(btn_prot, 10, 0);
    lv_obj_add_event_cb(btn_prot, on_prot_open, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lp = lv_label_create(btn_prot);
    lv_label_set_text(lp, LV_SYMBOL_WARNING "   OCP / OVP Limits");
    lv_obj_set_style_text_font(lp, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(lp, COL_AMBER_FG, 0);
    lv_obj_align(lp, LV_ALIGN_LEFT_MID, 8, 0);

    /* Tab 2: PSU Model Selector */
    lv_obj_t *btn_model = lv_button_create(panel);
    lv_obj_set_size(btn_model, 244, 62);
    lv_obj_set_pos(btn_model, 0, 114);
    lv_obj_set_ext_click_area(btn_model, 4);
    lv_obj_set_style_bg_color(btn_model, COL_BG_BTN, 0);
    lv_obj_set_style_bg_color(btn_model, COL_BG_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn_model, COL_BORDER, 0);
    lv_obj_set_style_border_width(btn_model, 1, 0);
    lv_obj_set_style_radius(btn_model, 10, 0);
    lv_obj_add_event_cb(btn_model, on_menu_open, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lm = lv_label_create(btn_model);
    lv_label_set_text(lm, LV_SYMBOL_SETTINGS "   PSU Model");
    lv_obj_set_style_text_font(lm, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(lm, COL_TEXT_PRI, 0);
    lv_obj_align(lm, LV_ALIGN_LEFT_MID, 8, 0);
}

/* ---------- Hamburger Menu: PSU Model Selector & Custom Config ---------- */

static void fmt_range_short(char *dst, size_t sz, const psu_ch_range_t *r)
{
    char vmin[12], vmax[12], imin[12], imax[12];
    if (r->min_mv % 1000U == 0) snprintf(vmin, sizeof(vmin), "%lu", (unsigned long)(r->min_mv / 1000U));
    else snprintf(vmin, sizeof(vmin), "%lu.%lu", (unsigned long)(r->min_mv / 1000U), (unsigned long)((r->min_mv % 1000U) / 100U));
    if (r->max_mv % 1000U == 0) snprintf(vmax, sizeof(vmax), "%lu", (unsigned long)(r->max_mv / 1000U));
    else snprintf(vmax, sizeof(vmax), "%lu.%lu", (unsigned long)(r->max_mv / 1000U), (unsigned long)((r->max_mv % 1000U) / 100U));
    if (r->min_ma % 1000U == 0) snprintf(imin, sizeof(imin), "%lu", (unsigned long)(r->min_ma / 1000U));
    else snprintf(imin, sizeof(imin), "%lu.%lu", (unsigned long)(r->min_ma / 1000U), (unsigned long)((r->min_ma % 1000U) / 100U));
    if (r->max_ma % 1000U == 0) snprintf(imax, sizeof(imax), "%lu", (unsigned long)(r->max_ma / 1000U));
    else snprintf(imax, sizeof(imax), "%lu.%lu", (unsigned long)(r->max_ma / 1000U), (unsigned long)((r->max_ma % 1000U) / 100U));

    if (r->min_mv == 0 && r->min_ma == 0) {
        snprintf(dst, sz, "%sV / %sA", vmax, imax);
    } else {
        snprintf(dst, sz, "%s-%sV / %s-%sA", vmin, vmax, imin, imax);
    }
}

static void menu_modal_refresh(void)
{
    for (uint8_t m = 0; m < PSU_MODEL_COUNT; m++) {
        bool sel = (m == s_ui.menu_sel_model);
        lv_obj_set_style_bg_color(s_ui.menu_model_btns[m],
            sel ? lv_color_hex(0x1E3A5F) : COL_BG_BTN, 0);
        lv_obj_set_style_border_color(s_ui.menu_model_btns[m],
            sel ? lv_color_hex(0x29B6F6) : COL_BORDER, 0);
        lv_obj_set_style_border_width(s_ui.menu_model_btns[m], sel ? 2 : 1, 0);
    }

    if (s_ui.menu_sel_model == PSU_MODEL_CUSTOM) {
        lv_obj_add_flag(s_ui.menu_preset_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.menu_custom_panel, LV_OBJ_FLAG_HIDDEN);

        for (uint8_t n = 0; n < PSU_NUM_CHANNELS; n++) {
            bool sel = ((n + 1) == s_ui.menu_custom_draft.num_channels);
            lv_obj_set_style_bg_color(s_ui.menu_out_cnt_btns[n],
                sel ? lv_color_hex(0x1E3A5F) : COL_BG_BTN, 0);
            lv_obj_set_style_border_color(s_ui.menu_out_cnt_btns[n],
                sel ? lv_color_hex(0x29B6F6) : COL_BORDER, 0);
        }

        char buf[16];
        for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
            if (ch < s_ui.menu_custom_draft.num_channels) {
                lv_obj_remove_flag(s_ui.menu_custom_rows[ch], LV_OBJ_FLAG_HIDDEN);
                const psu_ch_range_t *r = &s_ui.menu_custom_draft.ch[ch];
                fmt_milli(buf, sizeof(buf), r->min_mv, 2);
                lv_label_set_text(s_ui.menu_custom_val_lbl[ch][0], buf);
                fmt_milli(buf, sizeof(buf), r->max_mv, 2);
                lv_label_set_text(s_ui.menu_custom_val_lbl[ch][1], buf);
                fmt_milli(buf, sizeof(buf), r->min_ma, 2);
                lv_label_set_text(s_ui.menu_custom_val_lbl[ch][2], buf);
                fmt_milli(buf, sizeof(buf), r->max_ma, 2);
                lv_label_set_text(s_ui.menu_custom_val_lbl[ch][3], buf);
            } else {
                lv_obj_add_flag(s_ui.menu_custom_rows[ch], LV_OBJ_FLAG_HIDDEN);
            }
        }
    } else {
        lv_obj_add_flag(s_ui.menu_custom_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.menu_preset_panel, LV_OBJ_FLAG_HIDDEN);

        psu_profile_t p;
        psu_model_get_preset(s_ui.menu_sel_model, &p);

        char tbuf[48];
        snprintf(tbuf, sizeof(tbuf), "HP / Agilent %s  (%u Output%s)",
                 psu_model_name(p.model_id), p.num_channels, p.num_channels > 1 ? "s" : "");
        lv_label_set_text(s_ui.menu_preset_title, tbuf);

        char desc[256] = {0};
        size_t pos = 0;
        for (uint8_t ch = 0; ch < p.num_channels; ch++) {
            char rstr[64];
            fmt_range_short(rstr, sizeof(rstr), &p.ch[ch]);
            pos += (size_t)snprintf(desc + pos, sizeof(desc) - pos,
                                    "CH %u :   0 - %lu V   /   0 - %lu A\n",
                                    ch + 1,
                                    (unsigned long)(p.ch[ch].max_mv / 1000U),
                                    (unsigned long)(p.ch[ch].max_ma / 1000U));
        }
        lv_label_set_text(s_ui.menu_preset_desc, desc);
    }
}

static void on_menu_open(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.drawer_bg, LV_OBJ_FLAG_HIDDEN);
    psu_system_state_t st;
    psu_state_get_snapshot(&st);
    s_ui.menu_sel_model = st.profile.model_id;
    s_ui.menu_custom_draft = st.custom_profile;
    menu_modal_refresh();
    lv_obj_remove_flag(s_ui.menu_modal_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.menu_modal_bg);
}

static void on_menu_close(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_ui.menu_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void on_menu_model_click(lv_event_t *e)
{
    s_ui.menu_sel_model = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    menu_modal_refresh();
}

static void on_menu_out_cnt_click(lv_event_t *e)
{
    s_ui.menu_custom_draft.num_channels = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    menu_modal_refresh();
}

static void on_menu_custom_field_click(lv_event_t *e)
{
    uintptr_t tag = (uintptr_t)lv_event_get_user_data(e);
    uint8_t ch = (uint8_t)(tag >> 4);
    uint8_t field = (uint8_t)(tag & 0x0F);
    const psu_ch_range_t *r = &s_ui.menu_custom_draft.ch[ch];

    static const char *fnames[4] = { "MIN VOLTAGE", "MAX VOLTAGE", "MIN CURRENT", "MAX CURRENT" };
    static const edit_target_t targets[4] = {
        EDIT_TARGET_CUSTOM_MIN_V, EDIT_TARGET_CUSTOM_MAX_V,
        EDIT_TARGET_CUSTOM_MIN_A, EDIT_TARGET_CUSTOM_MAX_A,
    };
    bool is_curr = (field >= 2);
    uint32_t cur = (field == 0) ? r->min_mv : (field == 1) ? r->max_mv :
                   (field == 2) ? r->min_ma : r->max_ma;
    uint32_t hi  = is_curr ? 50000U : 120000U; /* up to 120V / 50A custom */

    char title[48];
    snprintf(title, sizeof(title), "CUSTOM CH %u - %s", ch + 1, fnames[field]);
    modal_open_generic(targets[field], ch, is_curr, cur, 0, hi, title);
}

static void on_menu_apply(lv_event_t *e)
{
    (void)e;
    psu_state_set_profile(s_ui.menu_sel_model, &s_ui.menu_custom_draft);
    lv_obj_add_flag(s_ui.menu_modal_bg, LV_OBJ_FLAG_HIDDEN);
}

static void create_menu_modal(lv_obj_t *parent)
{
    s_ui.menu_modal_bg = lv_obj_create(parent);
    lv_obj_set_size(s_ui.menu_modal_bg, BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    lv_obj_set_pos(s_ui.menu_modal_bg, 0, 0);
    lv_obj_set_style_bg_color(s_ui.menu_modal_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.menu_modal_bg, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_ui.menu_modal_bg, 0, 0);
    lv_obj_set_style_radius(s_ui.menu_modal_bg, 0, 0);
    lv_obj_remove_flag(s_ui.menu_modal_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.menu_modal_bg, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *box = lv_obj_create(s_ui.menu_modal_bg);
    lv_obj_set_size(box, 960, 536);
    lv_obj_center(box);
    lv_obj_set_style_bg_color(box, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(box, COL_BORDER, 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_all(box, 18, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_label_create(box);
    lv_label_set_text(hdr, "POWER SUPPLY MODEL & LIMITS");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hdr, COL_TEXT_PRI, 0);
    lv_obj_set_pos(hdr, 0, 2);

    /* Left column: 2x5 model selector grid */
    lv_obj_t *sub_l = lv_label_create(box);
    lv_label_set_text(sub_l, "HP / AGILENT 662xA SERIES");
    lv_obj_set_style_text_font(sub_l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub_l, COL_TEXT_SEC, 0);
    lv_obj_set_pos(sub_l, 0, 42);

    for (uint8_t m = 0; m < PSU_MODEL_COUNT; m++) {
        int col = m % 2;
        int row = m / 2;
        lv_obj_t *b = lv_button_create(box);
        lv_obj_set_size(b, 148, 52);
        lv_obj_set_pos(b, col * 158, 68 + row * 62);
        lv_obj_set_ext_click_area(b, 4);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_add_event_cb(b, on_menu_model_click, LV_EVENT_CLICKED, (void *)(uintptr_t)m);

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, psu_model_name(m));
        lv_obj_set_style_text_font(l, &lv_font_montserrat_18, 0);
        lv_obj_set_style_text_color(l, (m == PSU_MODEL_CUSTOM) ? COL_AMBER_FG : COL_TEXT_PRI, 0);
        lv_obj_center(l);
        s_ui.menu_model_btns[m] = b;
    }

    /* Bottom action buttons */
    lv_obj_t *btn_cancel = lv_button_create(box);
    lv_obj_set_size(btn_cancel, 148, 54);
    lv_obj_set_pos(btn_cancel, 0, 434);
    lv_obj_set_ext_click_area(btn_cancel, 6);
    lv_obj_set_style_bg_color(btn_cancel, lv_color_hex(0x374151), 0);
    lv_obj_set_style_radius(btn_cancel, 10, 0);
    lv_obj_add_event_cb(btn_cancel, on_menu_close, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lc = lv_label_create(btn_cancel);
    lv_label_set_text(lc, "CANCEL");
    lv_obj_set_style_text_font(lc, &lv_font_montserrat_18, 0);
    lv_obj_center(lc);

    lv_obj_t *btn_save = lv_button_create(box);
    lv_obj_set_size(btn_save, 148, 54);
    lv_obj_set_pos(btn_save, 158, 434);
    lv_obj_set_ext_click_area(btn_save, 6);
    lv_obj_set_style_bg_color(btn_save, lv_color_hex(0x2E7D32), 0);
    lv_obj_set_style_radius(btn_save, 10, 0);
    lv_obj_add_event_cb(btn_save, on_menu_apply, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ls = lv_label_create(btn_save);
    lv_label_set_text(ls, LV_SYMBOL_OK "  SAVE");
    lv_obj_set_style_text_font(ls, &lv_font_montserrat_18, 0);
    lv_obj_center(ls);

    /* Right column (x = 336..920): Preset Spec Panel */
    s_ui.menu_preset_panel = lv_obj_create(box);
    lv_obj_set_size(s_ui.menu_preset_panel, 582, 420);
    lv_obj_set_pos(s_ui.menu_preset_panel, 336, 68);
    lv_obj_set_style_bg_color(s_ui.menu_preset_panel, COL_BG_INSET, 0);
    lv_obj_set_style_border_color(s_ui.menu_preset_panel, COL_BORDER, 0);
    lv_obj_set_style_border_width(s_ui.menu_preset_panel, 1, 0);
    lv_obj_set_style_radius(s_ui.menu_preset_panel, 10, 0);
    lv_obj_set_style_pad_all(s_ui.menu_preset_panel, 20, 0);
    lv_obj_remove_flag(s_ui.menu_preset_panel, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.menu_preset_title = lv_label_create(s_ui.menu_preset_panel);
    lv_obj_set_style_text_font(s_ui.menu_preset_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_ui.menu_preset_title, lv_color_hex(0x29B6F6), 0);
    lv_obj_set_pos(s_ui.menu_preset_title, 0, 0);

    s_ui.menu_preset_desc = lv_label_create(s_ui.menu_preset_panel);
    lv_obj_set_style_text_font(s_ui.menu_preset_desc, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_ui.menu_preset_desc, COL_TEXT_PRI, 0);
    lv_obj_set_style_text_line_space(s_ui.menu_preset_desc, 14, 0);
    lv_obj_set_pos(s_ui.menu_preset_desc, 0, 52);

    lv_obj_t *hint = lv_label_create(s_ui.menu_preset_panel);
    lv_label_set_text(hint, "Model & last setpoints are saved across reboots.\nAll outputs always boot safely OFF.");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, COL_TEXT_SEC, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    /* Right column: Custom PSU Config Panel (visible only when CUSTOM is selected) */
    s_ui.menu_custom_panel = lv_obj_create(box);
    lv_obj_set_size(s_ui.menu_custom_panel, 582, 420);
    lv_obj_set_pos(s_ui.menu_custom_panel, 336, 68);
    lv_obj_set_style_bg_color(s_ui.menu_custom_panel, COL_BG_INSET, 0);
    lv_obj_set_style_border_color(s_ui.menu_custom_panel, COL_BORDER, 0);
    lv_obj_set_style_border_width(s_ui.menu_custom_panel, 1, 0);
    lv_obj_set_style_radius(s_ui.menu_custom_panel, 10, 0);
    lv_obj_set_style_pad_all(s_ui.menu_custom_panel, 16, 0);
    lv_obj_remove_flag(s_ui.menu_custom_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.menu_custom_panel, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *out_lbl = lv_label_create(s_ui.menu_custom_panel);
    lv_label_set_text(out_lbl, "OUTPUTS:");
    lv_obj_set_style_text_font(out_lbl, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(out_lbl, COL_TEXT_PRI, 0);
    lv_obj_set_pos(out_lbl, 0, 10);

    for (uint8_t n = 0; n < PSU_NUM_CHANNELS; n++) {
        lv_obj_t *b = lv_button_create(s_ui.menu_custom_panel);
        lv_obj_set_size(b, 64, 42);
        lv_obj_set_pos(b, 120 + n * 74, 2);
        lv_obj_set_ext_click_area(b, 4);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_add_event_cb(b, on_menu_out_cnt_click, LV_EVENT_CLICKED, (void *)(uintptr_t)(n + 1));

        char nbuf[4];
        snprintf(nbuf, sizeof(nbuf), "%u", n + 1);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, nbuf);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_18, 0);
        lv_obj_center(l);
        s_ui.menu_out_cnt_btns[n] = b;
    }

    /* Column headers */
    static const char *col_hdrs[4] = { "MIN V", "MAX V", "MIN A", "MAX A" };
    for (int f = 0; f < 4; f++) {
        lv_obj_t *chdr = lv_label_create(s_ui.menu_custom_panel);
        lv_label_set_text(chdr, col_hdrs[f]);
        lv_obj_set_style_text_font(chdr, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(chdr, COL_TEXT_SEC, 0);
        lv_obj_set_pos(chdr, 82 + f * 118, 62);
    }

    /* Per-channel editable rows (CH1..CH4) */
    for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
        lv_obj_t *row = lv_obj_create(s_ui.menu_custom_panel);
        lv_obj_set_size(row, 548, 62);
        lv_obj_set_pos(row, 0, 88 + ch * 74);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        s_ui.menu_custom_rows[ch] = row;

        char clbl[8];
        snprintf(clbl, sizeof(clbl), "CH %u", ch + 1);
        lv_obj_t *rl = lv_label_create(row);
        lv_label_set_text(rl, clbl);
        lv_obj_set_style_text_font(rl, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(rl, lv_color_hex(CH_ACCENT_HEX[ch]), 0);
        lv_obj_set_pos(rl, 2, 18);

        for (uint8_t f = 0; f < 4; f++) {
            lv_obj_t *fb = lv_button_create(row);
            lv_obj_set_size(fb, 108, 48);
            lv_obj_set_pos(fb, 78 + f * 118, 7);
            lv_obj_set_ext_click_area(fb, 4);
            lv_obj_set_style_bg_color(fb, COL_BG_BTN, 0);
            lv_obj_set_style_bg_color(fb, COL_BG_BTN_PR, LV_STATE_PRESSED);
            lv_obj_set_style_border_color(fb, COL_BORDER, 0);
            lv_obj_set_style_border_width(fb, 1, 0);
            lv_obj_set_style_radius(fb, 8, 0);
            uintptr_t tag = ((uintptr_t)ch << 4) | f;
            lv_obj_add_event_cb(fb, on_menu_custom_field_click, LV_EVENT_CLICKED, (void *)tag);

            lv_obj_t *vl = lv_label_create(fb);
            lv_label_set_text(vl, "0.00");
            lv_obj_set_style_text_font(vl, &lv_font_montserrat_18, 0);
            lv_obj_set_style_text_color(vl, COL_TEXT_PRI, 0);
            lv_obj_center(vl);
            s_ui.menu_custom_val_lbl[ch][f] = vl;
        }
    }
}

/* ---------- Top Bar & Channel Cards ---------- */

static void create_top_bar(lv_obj_t *scr)
{
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_set_size(bar, BOARD_LCD_H_RES, 58);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, COL_BG_PANEL, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(bar, COL_BORDER, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    /* Hamburger Menu button (folds out left navigation drawer) */
    lv_obj_t *menu_btn = lv_button_create(bar);
    lv_obj_set_size(menu_btn, 38, 36);
    lv_obj_set_pos(menu_btn, 8, 11);
    lv_obj_set_ext_click_area(menu_btn, 8);
    lv_obj_set_style_bg_color(menu_btn, COL_BG_BTN, 0);
    lv_obj_set_style_bg_color(menu_btn, COL_BG_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_radius(menu_btn, 8, 0);
    lv_obj_set_style_pad_all(menu_btn, 0, 0);
    lv_obj_add_event_cb(menu_btn, on_drawer_toggle, LV_EVENT_CLICKED, NULL);

    lv_obj_t *menu_lbl = lv_label_create(menu_btn);
    lv_label_set_text(menu_lbl, LV_SYMBOL_BARS);
    lv_obj_set_style_text_font(menu_lbl, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(menu_lbl, COL_TEXT_PRI, 0);
    lv_obj_center(menu_lbl);

    /* Instrument Model Number (dynamic from selected profile) */
    s_ui.title_lbl = lv_label_create(bar);
    lv_label_set_text(s_ui.title_lbl, "6624A");
    lv_obj_set_style_text_font(s_ui.title_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_ui.title_lbl, COL_TEXT_PRI, 0);
    lv_obj_set_pos(s_ui.title_lbl, 52, 18);

    /* Link Status Pill */
    s_ui.link_badge = lv_obj_create(bar);
    lv_obj_set_size(s_ui.link_badge, 106, 34);
    lv_obj_set_pos(s_ui.link_badge, 144, 12);
    lv_obj_set_style_radius(s_ui.link_badge, 17, 0);
    lv_obj_set_style_border_width(s_ui.link_badge, 0, 0);
    lv_obj_remove_flag(s_ui.link_badge, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.link_lbl = lv_label_create(s_ui.link_badge);
    lv_obj_set_style_text_font(s_ui.link_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.link_lbl);

    /* Watchdog Pill (tappable) */
    s_ui.wdg_btn = lv_button_create(bar);
    lv_obj_set_size(s_ui.wdg_btn, 130, 34);
    lv_obj_set_pos(s_ui.wdg_btn, 258, 12);
    lv_obj_set_ext_click_area(s_ui.wdg_btn, 6);
    lv_obj_set_style_radius(s_ui.wdg_btn, 17, 0);
    lv_obj_add_event_cb(s_ui.wdg_btn, on_wdg_toggle, LV_EVENT_CLICKED, NULL);

    s_ui.wdg_lbl = lv_label_create(s_ui.wdg_btn);
    lv_obj_set_style_text_font(s_ui.wdg_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.wdg_lbl);

    /* GPIB Address button (tappable) */
    lv_obj_t *addr_btn = lv_button_create(bar);
    lv_obj_set_size(addr_btn, 78, 36);
    lv_obj_set_pos(addr_btn, 396, 11);
    lv_obj_set_ext_click_area(addr_btn, 6);
    lv_obj_set_style_bg_color(addr_btn, COL_BG_BTN, 0);
    lv_obj_set_style_radius(addr_btn, 8, 0);
    lv_obj_add_event_cb(addr_btn, on_addr_open, LV_EVENT_CLICKED, NULL);

    s_ui.addr_btn_lbl = lv_label_create(addr_btn);
    lv_label_set_text(s_ui.addr_btn_lbl, "GPIB 1");
    lv_obj_set_style_text_font(s_ui.addr_btn_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.addr_btn_lbl);

    /* Total Power Readout (fixed-width digits + fixed W, clear of Backlight button) */
    lv_obj_t *pwr_tag = lv_label_create(bar);
    lv_label_set_text(pwr_tag, "PWR");
    lv_obj_set_style_text_font(pwr_tag, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(pwr_tag, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(pwr_tag, 486, 21);

    fixed_num_create(&s_ui.total_pwr_num, bar, 526, 18, 11, 5, 4, 3, 2,
                     &lv_font_montserrat_18, COL_TEXT_SEC, "W");
    fixed_num_set_milli(&s_ui.total_pwr_num, 0);

    /* Brightness button */
    lv_obj_t *br_btn = lv_button_create(bar);
    lv_obj_set_size(br_btn, 82, 36);
    lv_obj_set_pos(br_btn, 632, 11);
    lv_obj_set_ext_click_area(br_btn, 8);
    lv_obj_set_style_bg_color(br_btn, COL_BG_BTN, 0);
    lv_obj_set_style_radius(br_btn, 8, 0);
    lv_obj_add_event_cb(br_btn, on_brightness_cycle, LV_EVENT_CLICKED, NULL);

    s_ui.bright_btn_lbl = lv_label_create(br_btn);
    lv_label_set_text(s_ui.bright_btn_lbl, "BL 100%");
    lv_obj_set_style_text_font(s_ui.bright_btn_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.bright_btn_lbl);

    /* Battery status (real ADC voltage + LiPo %) */
    s_ui.bat_lbl = lv_label_create(bar);
    lv_label_set_text(s_ui.bat_lbl, LV_SYMBOL_CHARGE " USB");
    lv_obj_set_style_text_font(s_ui.bat_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ui.bat_lbl, COL_TEXT_SEC, 0);
    lv_obj_set_pos(s_ui.bat_lbl, 724, 19);

    /* Emergency ALL OFF button */
    lv_obj_t *all_off = lv_button_create(bar);
    lv_obj_set_size(all_off, 144, 42);
    lv_obj_set_pos(all_off, BOARD_LCD_H_RES - 156, 8);
    lv_obj_set_ext_click_area(all_off, 8);
    lv_obj_set_style_bg_color(all_off, COL_RED_BG, 0);
    lv_obj_set_style_bg_color(all_off, COL_RED_PR, LV_STATE_PRESSED);
    lv_obj_set_style_radius(all_off, 8, 0);
    lv_obj_add_event_cb(all_off, on_all_off_click, LV_EVENT_CLICKED, NULL);

    lv_obj_t *off_lbl = lv_label_create(all_off);
    lv_label_set_text(off_lbl, LV_SYMBOL_POWER "  ALL OFF");
    lv_obj_set_style_text_font(off_lbl, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(off_lbl, lv_color_white(), 0);
    lv_obj_center(off_lbl);
}

static void create_channel_card(lv_obj_t *scr, uint8_t ch)
{
    const int card_w = 496;
    const int card_h = 256;
    const int col = ch % 2;
    const int row = ch / 2;
    const int x = 10 + col * (card_w + 12);
    const int y = 68 + row * (card_h + 12);

    ch_card_ui_t *cui = &s_ui.ch[ch];
    lv_color_t accent = lv_color_hex(CH_ACCENT_HEX[ch]);

    cui->card = lv_obj_create(scr);
    lv_obj_set_size(cui->card, card_w, card_h);
    lv_obj_set_pos(cui->card, x, y);
    lv_obj_set_style_bg_color(cui->card, COL_BG_PANEL, 0);
    lv_obj_set_style_border_color(cui->card, COL_BORDER, 0);
    lv_obj_set_style_border_width(cui->card, 2, 0);
    lv_obj_set_style_radius(cui->card, 12, 0);
    lv_obj_set_style_clip_corner(cui->card, true, 0);
    lv_obj_set_style_pad_all(cui->card, 0, 0);
    lv_obj_remove_flag(cui->card, LV_OBJ_FLAG_SCROLLABLE);

    /* Left accent bar (clipped cleanly inside the rounded card corners) */
    lv_obj_t *strip = lv_obj_create(cui->card);
    lv_obj_set_size(strip, 7, lv_pct(100));
    lv_obj_set_pos(strip, 0, 0);
    lv_obj_set_style_bg_color(strip, accent, 0);
    lv_obj_set_style_border_width(strip, 0, 0);
    lv_obj_set_style_radius(strip, 0, 0);

    /* Channel title */
    char ch_name[16];
    snprintf(ch_name, sizeof(ch_name), "CH %u", ch + 1);
    lv_obj_t *lbl_ch = lv_label_create(cui->card);
    lv_label_set_text(lbl_ch, ch_name);
    lv_obj_set_style_text_font(lbl_ch, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(lbl_ch, accent, 0);
    lv_obj_set_pos(lbl_ch, 20, 14);

    /* Channel max range subtitle (dynamic from active PSU model/custom limits) */
    cui->range_lbl = lv_label_create(cui->card);
    lv_label_set_text(cui->range_lbl, CH_RANGE_STR[ch]);
    lv_obj_set_style_text_font(cui->range_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(cui->range_lbl, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(cui->range_lbl, 86, 20);

    /* CV/CC/OFF mode badge */
    cui->mode_badge = lv_obj_create(cui->card);
    lv_obj_set_size(cui->mode_badge, 56, 28);
    lv_obj_set_pos(cui->mode_badge, 178, 14);
    lv_obj_set_style_radius(cui->mode_badge, 6, 0);
    lv_obj_set_style_border_width(cui->mode_badge, 0, 0);
    lv_obj_remove_flag(cui->mode_badge, LV_OBJ_FLAG_SCROLLABLE);

    cui->mode_lbl = lv_label_create(cui->mode_badge);
    lv_obj_set_style_text_font(cui->mode_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(cui->mode_lbl);

    /* Power readout (fixed-width digits + fixed W) */
    fixed_num_create(&cui->power_num, cui->card, 252, 17, 11, 5, 4, 3, 2,
                     &lv_font_montserrat_18, COL_TEXT_SEC, "W");
    fixed_num_set_milli(&cui->power_num, 0);

    /* Output ON/OFF toggle button (expanded touch hitbox, unchanged visuals) */
    cui->out_btn = lv_button_create(cui->card);
    lv_obj_set_size(cui->out_btn, 108, 42);
    lv_obj_set_pos(cui->out_btn, card_w - 124, 9);
    lv_obj_set_ext_click_area(cui->out_btn, 12);
    lv_obj_set_style_radius(cui->out_btn, 8, 0);
    lv_obj_add_event_cb(cui->out_btn, on_ch_out_toggle, LV_EVENT_CLICKED, (void *)(uintptr_t)ch);

    cui->out_btn_lbl = lv_label_create(cui->out_btn);
    lv_obj_set_style_text_font(cui->out_btn_lbl, &lv_font_montserrat_18, 0);
    lv_obj_center(cui->out_btn_lbl);

    /* Measured Readouts Inset Box */
    lv_obj_t *meas_box = lv_obj_create(cui->card);
    lv_obj_set_size(meas_box, 460, 108);
    lv_obj_set_pos(meas_box, 20, 62);
    lv_obj_set_style_bg_color(meas_box, COL_BG_INSET, 0);
    lv_obj_set_style_border_color(meas_box, COL_BORDER, 0);
    lv_obj_set_style_border_width(meas_box, 1, 0);
    lv_obj_set_style_radius(meas_box, 10, 0);
    lv_obj_set_style_pad_all(meas_box, 0, 0);
    lv_obj_remove_flag(meas_box, LV_OBJ_FLAG_SCROLLABLE);

    /* Vertical divider inside measurement box */
    lv_obj_t *div = lv_obj_create(meas_box);
    lv_obj_set_size(div, 1, 84);
    lv_obj_set_pos(div, 229, 12);
    lv_obj_set_style_bg_color(div, COL_BORDER, 0);
    lv_obj_set_style_border_width(div, 0, 0);

    lv_obj_t *v_hdr = lv_label_create(meas_box);
    lv_label_set_text(v_hdr, "ACTUAL VOLTAGE");
    lv_obj_set_style_text_font(v_hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(v_hdr, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(v_hdr, 14, 10);

    /* Fixed-position VOUT: [tens][ones][.][d1][d2][d3] + fixed V */
    fixed_num_create(&cui->vout_num, meas_box, 14, 38, 27, 11, 8, 2, 3,
                     &lv_font_montserrat_44, COL_TEXT_PRI, "V");
    fixed_num_set_milli(&cui->vout_num, 0);

    lv_obj_t *i_hdr = lv_label_create(meas_box);
    lv_label_set_text(i_hdr, "ACTUAL CURRENT");
    lv_obj_set_style_text_font(i_hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(i_hdr, COL_TEXT_MUTED, 0);
    lv_obj_set_pos(i_hdr, 244, 10);

    /* Fixed-position IOUT: [tens][ones][.][d1][d2][d3] + fixed A (supports 10A+ models) */
    fixed_num_create(&cui->iout_num, meas_box, 244, 38, 27, 11, 8, 2, 3,
                     &lv_font_montserrat_44, COL_TEXT_PRI, "A");
    fixed_num_set_milli(&cui->iout_num, 0);

    /* Tappable VSET button */
    lv_obj_t *vset_btn = lv_button_create(cui->card);
    lv_obj_set_size(vset_btn, 224, 62);
    lv_obj_set_pos(vset_btn, 20, 180);
    lv_obj_set_ext_click_area(vset_btn, 6);
    lv_obj_set_style_bg_color(vset_btn, COL_BG_BTN, 0);
    lv_obj_set_style_bg_color(vset_btn, COL_BG_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(vset_btn, COL_BORDER, 0);
    lv_obj_set_style_border_width(vset_btn, 1, 0);
    lv_obj_set_style_radius(vset_btn, 10, 0);
    lv_obj_set_style_pad_all(vset_btn, 0, 0);
    lv_obj_add_event_cb(vset_btn, on_ch_vset_click, LV_EVENT_CLICKED, (void *)(uintptr_t)ch);

    lv_obj_t *vs_tag = lv_label_create(vset_btn);
    lv_label_set_text(vs_tag, "VSET  " LV_SYMBOL_EDIT);
    lv_obj_set_style_text_font(vs_tag, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(vs_tag, COL_TEXT_SEC, 0);
    lv_obj_set_pos(vs_tag, 14, 7);

    fixed_num_create(&cui->vset_num, vset_btn, 14, 28, 15, 7, 6, 2, 3,
                     &lv_font_montserrat_24, COL_TEXT_PRI, "V");
    fixed_num_set_milli(&cui->vset_num, 0);

    /* Tappable ISET button */
    lv_obj_t *iset_btn = lv_button_create(cui->card);
    lv_obj_set_size(iset_btn, 224, 62);
    lv_obj_set_pos(iset_btn, 256, 180);
    lv_obj_set_ext_click_area(iset_btn, 6);
    lv_obj_set_style_bg_color(iset_btn, COL_BG_BTN, 0);
    lv_obj_set_style_bg_color(iset_btn, COL_BG_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(iset_btn, COL_BORDER, 0);
    lv_obj_set_style_border_width(iset_btn, 1, 0);
    lv_obj_set_style_radius(iset_btn, 10, 0);
    lv_obj_set_style_pad_all(iset_btn, 0, 0);
    lv_obj_add_event_cb(iset_btn, on_ch_iset_click, LV_EVENT_CLICKED, (void *)(uintptr_t)ch);

    lv_obj_t *is_tag = lv_label_create(iset_btn);
    lv_label_set_text(is_tag, "ISET  " LV_SYMBOL_EDIT);
    lv_obj_set_style_text_font(is_tag, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(is_tag, COL_TEXT_SEC, 0);
    lv_obj_set_pos(is_tag, 14, 7);

    fixed_num_create(&cui->iset_num, iset_btn, 14, 28, 15, 7, 6, 2, 3,
                     &lv_font_montserrat_24, COL_TEXT_PRI, "A");
    fixed_num_set_milli(&cui->iset_num, 0);
}

void ui_psu_create(void)
{
    memset(&s_ui, 0, sizeof(s_ui));

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, COL_BG_MAIN, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    create_top_bar(scr);
    for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
        create_channel_card(scr, ch);
    }
    create_nav_drawer(scr);
    create_prot_modal(scr);
    create_menu_modal(scr);
    create_setpoint_modal(scr);
    create_addr_modal(scr);
}

static void set_label_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (strcmp(lv_label_get_text(lbl), txt) != 0) {
        lv_label_set_text(lbl, txt);
    }
}

void ui_psu_refresh(const psu_system_state_t *st)
{
    if (!st) return;

    static bool s_has_prev = false;
    static psu_system_state_t s_prev;

    /* Link status badge (also surfaces GPIB_COMM fault if Nano/PSU stops replying) */
    if (!s_has_prev || s_prev.link_state != st->link_state || s_prev.fault_flags != st->fault_flags) {
        switch (st->link_state) {
            case PSU_LINK_CONNECTED:
                if (st->fault_flags & PSU_FAULT_GPIB_COMM) {
                    lv_obj_set_style_bg_color(s_ui.link_badge, COL_AMBER_BG, 0);
                    lv_obj_set_style_text_color(s_ui.link_lbl, COL_AMBER_FG, 0);
                    lv_label_set_text(s_ui.link_lbl, "GPIB ERR");
                } else {
                    lv_obj_set_style_bg_color(s_ui.link_badge, COL_GREEN_BG, 0);
                    lv_obj_set_style_text_color(s_ui.link_lbl, COL_GREEN_FG, 0);
                    lv_label_set_text(s_ui.link_lbl, "LINK OK");
                }
                break;
            case PSU_LINK_LOST:
            case PSU_LINK_FAILSAFE:
                lv_obj_set_style_bg_color(s_ui.link_badge, COL_RED_BG, 0);
                lv_obj_set_style_text_color(s_ui.link_lbl, COL_RED_FG, 0);
                lv_label_set_text(s_ui.link_lbl, st->link_state == PSU_LINK_FAILSAFE ? "FAILSAFE" : "LINK LOST");
                break;
            case PSU_LINK_DEMO:
            default:
                lv_obj_set_style_bg_color(s_ui.link_badge, COL_AMBER_BG, 0);
                lv_obj_set_style_text_color(s_ui.link_lbl, COL_AMBER_FG, 0);
                lv_label_set_text(s_ui.link_lbl, "DEMO MODE");
                break;
        }
    }

    /* Watchdog badge */
    if (!s_has_prev || s_prev.watchdog_enabled != st->watchdog_enabled) {
        if (st->watchdog_enabled) {
            lv_obj_set_style_bg_color(s_ui.wdg_btn, lv_color_hex(0x1E3A5F), 0);
            lv_obj_set_style_text_color(s_ui.wdg_lbl, lv_color_hex(0x90CAF9), 0);
            lv_label_set_text(s_ui.wdg_lbl, "FAILSAFE: 3.0s");
        } else {
            lv_obj_set_style_bg_color(s_ui.wdg_btn, COL_AMBER_BG, 0);
            lv_obj_set_style_text_color(s_ui.wdg_lbl, COL_AMBER_FG, 0);
            lv_label_set_text(s_ui.wdg_lbl, "WDG: BYPASSED");
        }
    }

    /* GPIB Address & Brightness */
    char buf[32];
    if (!s_has_prev || s_prev.gpib_addr != st->gpib_addr) {
        snprintf(buf, sizeof(buf), "GPIB %u", st->gpib_addr);
        set_label_if_changed(s_ui.addr_btn_lbl, buf);
    }
    if (!s_has_prev || s_prev.brightness_pct != st->brightness_pct) {
        snprintf(buf, sizeof(buf), "BL %u%%", st->brightness_pct);
        set_label_if_changed(s_ui.bright_btn_lbl, buf);
    }

    if (!s_has_prev || s_prev.battery_present != st->battery_present ||
        s_prev.battery_pct != st->battery_pct || (s_prev.battery_mv / 10) != (st->battery_mv / 10)) {
        if (!st->battery_present) {
            set_label_if_changed(s_ui.bat_lbl, LV_SYMBOL_CHARGE " USB");
            lv_obj_set_style_text_color(s_ui.bat_lbl, COL_TEXT_SEC, 0);
        } else {
            const char *bat_sym = (st->battery_pct > 75) ? LV_SYMBOL_BATTERY_FULL :
                                  (st->battery_pct > 45) ? LV_SYMBOL_BATTERY_2 :
                                  (st->battery_pct > 20) ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
            snprintf(buf, sizeof(buf), "%s %u%% %u.%02uV",
                     bat_sym, st->battery_pct,
                     (unsigned)(st->battery_mv / 1000),
                     (unsigned)((st->battery_mv % 1000) / 10));
            set_label_if_changed(s_ui.bat_lbl, buf);
            lv_color_t bcol = (st->battery_pct <= 15) ? COL_RED_FG :
                              (st->battery_pct <= 35) ? COL_AMBER_FG : COL_GREEN_FG;
            lv_obj_set_style_text_color(s_ui.bat_lbl, bcol, 0);
        }
    }

    /* Active PSU model title, channel count visibility, and per-channel range labels */
    if (!s_has_prev || memcmp(&s_prev.profile, &st->profile, sizeof(st->profile)) != 0) {
        set_label_if_changed(s_ui.title_lbl, psu_model_name(st->profile.model_id));
        for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
            if (ch < st->profile.num_channels) {
                lv_obj_remove_flag(s_ui.ch[ch].card, LV_OBJ_FLAG_HIDDEN);
                char rstr[64];
                fmt_range_short(rstr, sizeof(rstr), &st->profile.ch[ch]);
                set_label_if_changed(s_ui.ch[ch].range_lbl, rstr);
            } else {
                lv_obj_add_flag(s_ui.ch[ch].card, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    uint64_t total_mw = 0;

    for (uint8_t ch = 0; ch < PSU_NUM_CHANNELS; ch++) {
        if (ch >= st->profile.num_channels) {
            continue;
        }
        const psu_ch_telemetry_t *t = &st->ch[ch];
        const psu_ch_telemetry_t *p = &s_prev.ch[ch];
        ch_card_ui_t *cui = &s_ui.ch[ch];
        bool on = (t->output_on != 0);

        uint32_t mw = (uint32_t)((uint64_t)t->vout_mv * t->iout_ma / 1000ULL);
        total_mw += mw;

        /* Card border, background & output button (only when output state changes) */
        if (!s_has_prev || p->output_on != t->output_on) {
            lv_obj_set_style_bg_color(cui->card, on ? COL_BG_PANEL_ON : COL_BG_PANEL, 0);
            lv_obj_set_style_border_color(cui->card, on ? lv_color_hex(CH_ACCENT_HEX[ch]) : COL_BORDER, 0);

            if (on) {
                lv_obj_set_style_bg_color(cui->out_btn, lv_color_hex(0x2E7D32), 0);
                lv_obj_set_style_text_color(cui->out_btn_lbl, lv_color_white(), 0);
                lv_label_set_text(cui->out_btn_lbl, LV_SYMBOL_POWER "  ON");
            } else {
                lv_obj_set_style_bg_color(cui->out_btn, lv_color_hex(0x2D333B), 0);
                lv_obj_set_style_text_color(cui->out_btn_lbl, COL_TEXT_SEC, 0);
                lv_label_set_text(cui->out_btn_lbl, "OFF");
            }
            fixed_num_set_color(&cui->vout_num, on ? COL_TEXT_PRI : COL_TEXT_MUTED);
        }

        /* Regulation mode badge */
        if (!s_has_prev || p->reg_mode != t->reg_mode || p->output_on != t->output_on) {
            switch (t->reg_mode) {
                case PSU_REG_CV:
                    lv_obj_set_style_bg_color(cui->mode_badge, COL_GREEN_BG, 0);
                    lv_obj_set_style_text_color(cui->mode_lbl, COL_GREEN_FG, 0);
                    lv_label_set_text(cui->mode_lbl, "CV");
                    break;
                case PSU_REG_CC:
                    lv_obj_set_style_bg_color(cui->mode_badge, COL_AMBER_BG, 0);
                    lv_obj_set_style_text_color(cui->mode_lbl, COL_AMBER_FG, 0);
                    lv_label_set_text(cui->mode_lbl, "CC");
                    break;
                case PSU_REG_OVP:
                case PSU_REG_OCP:
                    lv_obj_set_style_bg_color(cui->mode_badge, COL_RED_BG, 0);
                    lv_obj_set_style_text_color(cui->mode_lbl, COL_RED_FG, 0);
                    lv_label_set_text(cui->mode_lbl, t->reg_mode == PSU_REG_OVP ? "OVP" : "OCP");
                    break;
                default:
                    lv_obj_set_style_bg_color(cui->mode_badge, lv_color_hex(0x2D333B), 0);
                    lv_obj_set_style_text_color(cui->mode_lbl, COL_TEXT_MUTED, 0);
                    lv_label_set_text(cui->mode_lbl, "OFF");
                    break;
            }
            fixed_num_set_color(&cui->iout_num,
                !on ? COL_TEXT_MUTED : (t->reg_mode == PSU_REG_CC ? COL_AMBER_FG : lv_color_hex(0x80DEEA)));
        }

        /* Power */
        fixed_num_set_milli(&cui->power_num, mw);

        /* Measured V & I */
        if (!s_has_prev || p->vout_mv != t->vout_mv) {
            fixed_num_set_milli(&cui->vout_num, t->vout_mv);
        }

        if (!s_has_prev || p->iout_ma != t->iout_ma) {
            fixed_num_set_milli(&cui->iout_num, t->iout_ma);
        }

        /* Setpoints */
        if (!s_has_prev || p->vset_mv != t->vset_mv) {
            fixed_num_set_milli(&cui->vset_num, t->vset_mv);
        }

        if (!s_has_prev || p->iset_ma != t->iset_ma) {
            fixed_num_set_milli(&cui->iset_num, t->iset_ma);
        }
    }

    fixed_num_set_milli(&s_ui.total_pwr_num, (uint32_t)total_mw);

    s_prev = *st;
    s_has_prev = true;
}
