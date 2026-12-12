/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: aic_ain — ALSA PCM capture (similar to aic_audio_render)
 */

#ifndef __AIC_AIN_H__
#define __AIC_AIN_H__

#include "mpp_dec_type.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

#define AIC_AIN_DEV_NUM_MAX       4

struct aic_ain_caps {
	s32 max_devices;
};

struct aic_ain_attr {
	s32 channels;
	s32 sample_rate;
	s32 bits_per_sample;
	s32 period_frames;      /* frames per ALSA period     */
	s32 period_count;       /* number of ALSA periods     */
};

struct aic_ain {
	/* init: open pcm device dev_id (e.g. "hw:0,1") */
	s32 (*init)(struct aic_ain *capture, const char *dev_id);

	/* destroy: close pcm and free resources */
	s32 (*destroy)(struct aic_ain *capture);

	/* set capture parameters (must be called after init) */
	s32 (*set_attr)(struct aic_ain *capture,
			struct aic_ain_attr *attr);

	/* get the capture parameters currently in effect */
	s32 (*get_attr)(struct aic_ain *capture,
			struct aic_ain_attr *attr);

	/* read: read len bytes into buf, returns bytes read or <0 on error */
	s32 (*read)(struct aic_ain *capture, void *buf, s32 len);

	/* pause: stop / start capture stream (1 = pause, 0 = resume) */
	s32 (*pause)(struct aic_ain *capture, s32 enable);
};

#define aic_ain_init(c, dev)   \
		((struct aic_ain *)(c))->init(c, dev)
#define aic_ain_destroy(c)     \
		((struct aic_ain *)(c))->destroy(c)
#define aic_ain_set_attr(c, a) \
		((struct aic_ain *)(c))->set_attr(c, a)
#define aic_ain_get_attr(c, a) \
		((struct aic_ain *)(c))->get_attr(c, a)
#define aic_ain_read(c, b, l)  \
		((struct aic_ain *)(c))->read(c, b, l)
#define aic_ain_pause(c, e)    \
		((struct aic_ain *)(c))->pause(c, e)

s32 aic_ain_create(struct aic_ain **capture);
s32 aic_ain_get_capacity(struct aic_ain_caps *caps);

#ifdef __cplusplus
}
#endif /* End of #ifdef __cplusplus */

#endif
