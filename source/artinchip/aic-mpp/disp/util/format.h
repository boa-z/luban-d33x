/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _UTIL_FORMAT_H_
#define _UTIL_FORMAT_H_

#include <stdbool.h>
#include <stdint.h>
#include <video/mpp_types.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * struct util_format_info - Unified format descriptor
 * @drm_fourcc:  DRM fourcc code
 * @mpp_fmt:     MPP pixel format enum
 * @planes:      Number of planes
 * @bpp:         Effective bits per full-image pixel per plane
 *               (used for stride = width * bpp / 8; 0 = unused)
 * @hsub:        Horizontal chroma subsampling (1 = none)
 * @vsub:        Vertical chroma subsampling (1 = none)
 * @is_yuv:      True for YUV formats
 *
 * For chroma-subsampled planes (NV12 UV, YUV420 U/V, ...) the value
 * is scaled so that width * bpp / 8 yields the correct bytes-per-row
 * even though a single chroma "pixel" covers more than one luma pixel.
 *
 * Single table drives fourcc conversion, plane count, stride
 * computation, and the planner's scaler alignment/YUV checks.
 */
struct util_format_info {
	uint32_t drm_fourcc;
	int      mpp_fmt;
	int      planes;
	int      bpp[4];
	uint8_t  hsub;
	uint8_t  vsub;
	bool     is_yuv;
};

/**
 * util_format_lookup_drm - Look up format info by DRM fourcc
 *
 * Return: Pointer to static entry, NULL if not found.
 */
const struct util_format_info *util_format_lookup_drm(uint32_t drm_fourcc);

/**
 * util_format_lookup_mpp - Look up format info by MPP pixel format
 *
 * Return: Pointer to static entry, NULL if not found.
 */
const struct util_format_info *util_format_lookup_mpp(enum mpp_pixel_format mpp_fmt);

/**
 * util_format_to_drm_fourcc - Convert MPP pixel format to DRM fourcc
 *
 * Return: DRM fourcc code on success, 0 on failure.
 */
uint32_t util_format_to_drm_fourcc(enum mpp_pixel_format mpp_fmt);

/**
 * util_format_plane_count - Get number of planes for a DRM fourcc
 *
 * Return: Number of planes (1-3), 0 on unsupported format.
 */
int util_format_plane_count(uint32_t drm_fourcc);

#ifdef __cplusplus
}
#endif

#endif /* _UTIL_FORMAT_H_ */
