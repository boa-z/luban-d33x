/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef UI_MAIN_H
#define UI_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

void ui_init_hw0(void);

void ui_bg_set_running(bool running);
void ui_bg_set_visible(bool visible);
void ui_bg_set_period(uint32_t period_ms);
void ui_bg_set_color(uint32_t rgb);
void ui_bg_set_mode(uint32_t mode);
void ui_bg_set_layers(uint32_t layers);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* UI_MAIN_H */
