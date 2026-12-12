/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  huahui <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_DRM_DRV_H_
#define _ARTINCHIP_DRM_DRV_H_

#include <linux/platform_device.h>
#include <drm/drm_print.h>
#include <drm/drm_plane.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>

#include <drm/artinchip_drm.h>

#include "artinchip_reg_util.h"

#define to_artinchip_plane(target)\
	container_of(target, struct artinchip_drm_plane, base)

#define to_artinchip_plane_state(target)\
	container_of(target, struct artinchip_plane_state, base)

/**
 * struct artinchip_pending_line_event - pending line event with embedded DRM event
 *
 * This structure embeds &struct drm_pending_event as its first member,
 * followed by custom event data (&struct drm_artinchip_line_event).
 * This follows the standard DRM pattern where @base must be the first
 * member element (see drm_event_reserve_init() documentation).
 */
struct artinchip_pending_line_event {
	/** @base: Base DRM pending event, MUST be the first member */
	struct drm_pending_event base;
	/** @event: Custom line event data delivered to userspace */
	struct drm_artinchip_line_event event;
};

struct artinchip_layer_desc {
	unsigned int layer_id;
	const uint32_t *pixel_formats;
	unsigned int num_pixel_formats;
	unsigned int num_rect;
	unsigned int max_scaler_width;	/* 0: scaling is not supported */
	unsigned int capabilities;
};

struct plane_properties {
	struct drm_property *colorkey;
	struct drm_property *colorkey_en;
	struct drm_property *alpha_en;
	struct drm_property *alpha_mode;
	struct drm_property *global_alpha;
	struct drm_property *rect_zpos;
	struct drm_property *kind;
	struct drm_property *layer_id;
};

struct artinchip_drm_plane {
	struct drm_plane base;
	const struct artinchip_layer_desc *desc;
	bool enable;

	unsigned int rect_id;
	struct list_head list;

	struct plane_properties props;
};

struct artinchip_plane_state {
	struct drm_plane_state base;

	unsigned int colorkey;
	unsigned int colorkey_en;
	unsigned int alpha_en;
	unsigned int alpha_mode;
	unsigned int global_alpha;
	unsigned int rect_zpos;
	unsigned int kind;
};

extern struct platform_driver artinchip_rgb_driver;
extern struct platform_driver artinchip_lvds_driver;
extern struct platform_driver artinchip_tve_driver;
extern struct platform_driver artinchip_de_driver;
extern struct platform_driver artinchip_dsi_driver;
extern struct platform_driver artinchip_dbi_driver;

struct drm_atomic_state;

int artinchip_drm_logo_takeover(struct drm_device *drm);
int artinchip_drm_logo_atomic_check(struct drm_device *dev,
				    struct drm_atomic_state *state);
void artinchip_drm_logo_cleanup(struct drm_device *drm);

#endif /* _ARTINCHIP_DRM_DRV_H_ */
