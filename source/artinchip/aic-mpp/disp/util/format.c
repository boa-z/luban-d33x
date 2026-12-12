/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdio.h>
#include <drm/drm_fourcc.h>
#include "util/format.h"
#include "util/print.h"

/*
 * Unified format table — single source of truth for:
 *   - fourcc conversion (mpp <-> drm)
 *   - plane count
 *   - bits-per-pixel per plane (for stride computation)
 */
static const struct util_format_info _util_format_table[] = {
	/* RGB / packed — 1 plane, no subsampling */
	{ DRM_FORMAT_ARGB8888, MPP_FMT_ARGB_8888, 1, { 32 }, 1, 1, false },
	{ DRM_FORMAT_XRGB8888, MPP_FMT_XRGB_8888, 1, { 32 }, 1, 1, false },
	{ DRM_FORMAT_ABGR8888, MPP_FMT_ABGR_8888, 1, { 32 }, 1, 1, false },
	{ DRM_FORMAT_RGBA8888, MPP_FMT_RGBA_8888, 1, { 32 }, 1, 1, false },
	{ DRM_FORMAT_BGRA8888, MPP_FMT_BGRA_8888, 1, { 32 }, 1, 1, false },
	{ DRM_FORMAT_RGB888,   MPP_FMT_RGB_888,   1, { 24 }, 1, 1, false },
	{ DRM_FORMAT_BGR888,   MPP_FMT_BGR_888,   1, { 24 }, 1, 1, false },
	{ DRM_FORMAT_RGB565,   MPP_FMT_RGB_565,   1, { 16 }, 1, 1, false },

	/* YUV semi-planar — 2 planes: Y + UV interleaved
	 * bpp: effective bits per full-image pixel (stride = width * bpp / 8)
	 * UV plane row = (W/2 * 2 bytes) = W bytes → effective bpp = 8 */
	{ DRM_FORMAT_NV12,     MPP_FMT_NV12,      2, { 8, 8 }, 2, 2, true },
	{ DRM_FORMAT_NV21,     MPP_FMT_NV21,      2, { 8, 8 }, 2, 2, true },
	{ DRM_FORMAT_NV16,     MPP_FMT_NV16,      2, { 8, 8 }, 2, 1, true },
	{ DRM_FORMAT_NV61,     MPP_FMT_NV61,      2, { 8, 8 }, 2, 1, true },

	/* YUV planar — 3 planes: Y + U + V
	 * U/V planes are half-width → effective bpp = 4 */
	{ DRM_FORMAT_YUV420,   MPP_FMT_YUV420P,   3, { 8, 4, 4 }, 2, 2, true },
	{ DRM_FORMAT_YUV422,   MPP_FMT_YUV422P,   3, { 8, 4, 4 }, 2, 1, true },
};

#define NR_FORMATS (sizeof(_util_format_table) / sizeof(_util_format_table[0]))

/*
 * Lookup by key
 */
const struct util_format_info *util_format_lookup_drm(uint32_t drm_fourcc)
{
	for (size_t i = 0; i < NR_FORMATS; i++) {
		if (_util_format_table[i].drm_fourcc == drm_fourcc)
			return &_util_format_table[i];
	}
	return NULL;
}

const struct util_format_info *util_format_lookup_mpp(enum mpp_pixel_format mpp_fmt)
{
	for (size_t i = 0; i < NR_FORMATS; i++) {
		if (_util_format_table[i].mpp_fmt == mpp_fmt)
			return &_util_format_table[i];
	}
	return NULL;
}

/*
 * Public convenience wrappers (thin, no duplicated logic)
 */
uint32_t util_format_to_drm_fourcc(enum mpp_pixel_format mpp_fmt)
{
	const struct util_format_info *f = util_format_lookup_mpp(mpp_fmt);

	if (!f) {
		DISP_WARN("Unsupported MPP format: %d\n", mpp_fmt);
		return 0;
	}
	return f->drm_fourcc;
}

int util_format_plane_count(uint32_t drm_fourcc)
{
	const struct util_format_info *f = util_format_lookup_drm(drm_fourcc);

	if (!f) {
		DISP_WARN("Unsupported DRM format: 0x%08x\n", drm_fourcc);
		return 0;
	}
	return f->planes;
}
