/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_DISP_ENHANCE_H_
#define _ARTINCHIP_DISP_ENHANCE_H_

#include <linux/types.h>

#define DISP_ENHANCE_HUE_MIN			(-180)
#define DISP_ENHANCE_HUE_MAX			180
#define DISP_ENHANCE_SAT_MIN			(-100)
#define DISP_ENHANCE_SAT_MAX			100
#define DISP_ENHANCE_BRI_MIN			(-100)
#define DISP_ENHANCE_BRI_MAX			100
#define DISP_ENHANCE_CON_MIN			(-100)
#define DISP_ENHANCE_CON_MAX			100

#define CCM_COEF_NUM				12

struct artinchip_disp_enhance {
	s32 hue;
	s32 saturation;
	s32 brightness;
	s32 contrast;
};

bool artinchip_disp_enhance_is_neutral(const struct artinchip_disp_enhance *enhance);
void artinchip_disp_enhance_matrix(const struct artinchip_disp_enhance *enhance,
				   u32 ccm[CCM_COEF_NUM]);

#endif /* _ARTINCHIP_DISP_ENHANCE_H_ */
