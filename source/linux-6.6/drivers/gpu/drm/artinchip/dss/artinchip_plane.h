/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_PLANE_H_
#define _ARTINCHIP_PLANE_H_

#define DE_CSC_COEFFS_NUM			12

/* this two macros assumes 16 fractional bits which is standard in DRM */
#define DE_SCALER_SCALE_MIN		(1UL << 11)
#define DE_SCALER_SCALE_MAX		(1UL << 21)

int artinchip_de_port_layers_init(struct drm_device *drm_dev,
				struct artinchip_de *de, int possible_crtcs);


#endif /* _ARTINCHIP_PLANE_H_ */
