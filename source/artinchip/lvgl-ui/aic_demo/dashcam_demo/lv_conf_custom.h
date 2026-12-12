/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * lv_conf_custom.h for custom lv_conf.h file
 * example :
 *     #undef LV_USE_LOG
 *     #define LV_USE_LOG 1
 */

/* LVGL custom config for dashcam demo */
#ifndef LV_CONF_CUSTOM_H
#define LV_CONF_CUSTOM_H
#define LV_USE_AIC_SIMULATOR 0
#define LV_BIN_DECODER_RAM_LOAD 1
#endif
