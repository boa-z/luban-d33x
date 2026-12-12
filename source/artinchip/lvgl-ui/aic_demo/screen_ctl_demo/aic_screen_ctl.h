/*
 * Copyright (C) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef AIC_SCREEN_CTL_H
#define AIC_SCREEN_CTL_H

#ifdef __cplusplus
extern "C" {
#endif

#define LV_AIC_SCREEN_CTL
#define LV_SCREEN_DSI

/* ---- ESD Monitor ---- */
#define DSI_READ_PATH           "/sys/devices/platform/soc/18a00000.de/debug/dsi_read"
#define DISP_RESET_PATH         "/sys/devices/platform/soc/soc:display-fb/debug/reset"

#define ESD_CHECK_PERIOD_MS     100
#define DSI_DCS_CMD_VAL         0xc
#define DSI_EXPECTED_VAL        0x00    /* TODO: replace with expected normal value */

#define _STR(s)                 #s
#define STR(s)                  _STR(s)
#define DSI_DCS_CMD_STR         STR(DSI_DCS_CMD_VAL) "\n"

void screen_ctl_init(void);

#ifdef __cplusplus
}
#endif

#endif /* AIC_SCREEN_CTL_H */
