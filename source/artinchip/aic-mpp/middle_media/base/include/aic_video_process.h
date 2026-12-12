/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: video process interface — vtable for GE-based scale/rotate/crop/convert
 */

#ifndef AIC_VIDEO_PROCESS_H
#define AIC_VIDEO_PROCESS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <video/mpp_types.h>
#include <video/artinchip_ge.h>

/**
 * struct aic_video_process - video process interface (vtable)
 *
 * All operations take the base pointer as the first argument.
 * Callers use the convenience macros below to dispatch.
 *
 * Implementations embed this struct as the first member of their
 * private context and populate the function pointers at create time.
 */
struct aic_video_process {
	int (*init)(struct aic_video_process *vp);
	void (*destroy)(struct aic_video_process *vp);

	/**
	 * process - scale + rotate + flip src frame into dst in one pass
	 * @src:   source frame
	 * @dst:   destination frame (pre-allocated, correct post-rotation dimensions)
	 * @flags: combination of:
	 *         MPP_ROTATION_0 / MPP_ROTATION_90 / MPP_ROTATION_180 / MPP_ROTATION_270
	 *         MPP_FLIP_H
	 *         MPP_FLIP_V
	 *
	 * Return: 0 on success, negative on error.
	 */
	int (*process)(struct aic_video_process *vp,
		       struct mpp_frame *src, struct mpp_frame *dst,
		       unsigned int flags);
};

/**
 * aic_vp_create - create a video process context
 * @vp: output pointer, set to the new process instance on success
 *
 * Allocates the context and wires up the vtable. Call aic_vp_init()
 * afterwards to open the GE device before using aic_vp_process().
 *
 * Return: 0 on success, negative on failure.
 */
int aic_vp_create(struct aic_video_process **vp);

/*
 * Convenience macros — dispatch through the vtable
 */

#define aic_vp_init(vp) \
	((struct aic_video_process *)(vp))->init(vp)

#define aic_vp_destroy(vp) \
	((struct aic_video_process *)(vp))->destroy(vp)

#define aic_vp_process(vp, src, dst, flags) \
	((struct aic_video_process *)(vp))->process(vp, src, dst, flags)

#ifdef __cplusplus
}
#endif

#endif /* AIC_VIDEO_PROCESS_H */
