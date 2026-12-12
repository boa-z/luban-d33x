/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  huahui <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_DRM_H_
#define _ARTINCHIP_DRM_H_

#include <drm/drm.h>

#if defined(__cplusplus)
extern "C" {
#endif

enum drm_artinchip_alpha_mode {
	DRM_ARTINCHIP_PIXEL_ALPHA_MODE,
	DRM_ARTINCHIP_GLOBAL_ALPHA_MODE,
	DRM_ARTINCHIP_MIXDER_ALPHA_MODE,
};

enum drm_artinchip_plane_class {
	DRM_ARTINCHIP_RECT_PLANE,
	DRM_ARTINCHIP_LAYER_PLANE,
};

#define DRM_ARTINCHIP_LINE_EVENT		0x80000000

struct drm_artinchip_line_event {
	struct drm_event	base;

	__u64			sequence;
	__u32			crtc_id;
	__u32			tv_sec;
	__u32			tv_usec;
};

struct drm_artinchip_wait_line {
	__u32			crtc_id;
	__u32			pad;
};

#define DRM_ARTINCHIP_WAIT_LINE_EVENT			0x01

#define DRM_IOCTL_ARTINCHIP_WAIT_LINE_EVENT				\
	DRM_IOWR(DRM_COMMAND_BASE + DRM_ARTINCHIP_WAIT_LINE_EVENT,	\
		 struct drm_artinchip_wait_line)

#if defined(__cplusplus)
}
#endif

#endif /* _ARTINCHIP_DRM_H_ */
