/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Schmidt Franz */

#pragma once

#include "psu_state.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Create the 1024x600 4-channel HP 6624A bench controller UI.
 * Must be called while holding the LVGL port lock.
 */
void ui_psu_create(void);

/**
 * Refresh all dynamic readouts, badges, and status indicators from state snapshot.
 * Must be called while holding the LVGL port lock.
 */
void ui_psu_refresh(const psu_system_state_t *st);

#ifdef __cplusplus
}
#endif
