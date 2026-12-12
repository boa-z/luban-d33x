/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: aic_video_in — VIN (Video Input) API (DVP / CSI)
 */

#ifndef __AIC_VIDEO_IN_H__
#define __AIC_VIDEO_IN_H__

#include "mpp_dec_type.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AIC_VIN_BUF_NUM_MAX       6
#define AIC_VIN_BUF_NUM_MIN       4
#define AIC_VIN_DEV_NUM_MAX       4

enum aic_vin_type {
	AIC_VIN_DVP = 0,
	AIC_VIN_CSI,
};

struct aic_vin_attr {
	int width;
	int height;
	enum mpp_pixel_format pix_fmt;
	int framerate;
	int buf_num;	/* number of V4L2 buffers (1 ~ AIC_VIN_BUF_NUM_MAX) */
};

struct aic_vin_buf {
	int		fd[3];		/* dmabuf fd per plane */
	void		*vaddr[3];	/* virtual address per plane */
	int		stride[3];	/* stride per plane */
	int		width;
	int		height;
	int		nplanes;	/* number of planes */
	int		size;		/* total buffer size */
	int		index;		/* V4L2 buffer index */
	int64_t		pts;		/* timestamp in us */
};

struct aic_vin {
	/**
	 * init - open V4L2 device and subdev
	 * @dev_id:   video device index (0 → /dev/video0, 1 → /dev/video1, ...)
	 *            sensor and VIN subdev are auto-resolved internally
	 * @vin_type: AIC_VIN_DVP or AIC_VIN_CSI
	 */
	int (*init)(struct aic_vin *v, int dev_id,
		    enum aic_vin_type vin_type);

	int (*destroy)(struct aic_vin *v);

	int (*set_attr)(struct aic_vin *v,
			struct aic_vin_attr *attr);

	/**
	 * get_attr - get current attributes
	 * @attr: output attr
	 * return: 0 on success, negative on error
	 */
	int (*get_attr)(struct aic_vin *v,
			struct aic_vin_attr *attr);

	/** start streaming */
	int (*start)(struct aic_vin *v);

	/** stop streaming */
	int (*stop)(struct aic_vin *v);

	/**
	 * get_frame - dequeue one captured frame (blocking)
	 * @buf: output buffer info
	 * return: 0 on success, negative on error
	 */
	int (*get_frame)(struct aic_vin *v,
			 struct aic_vin_buf *buf);

	/**
	 * put_frame - return buffer to V4L2 queue
	 */
	int (*put_frame)(struct aic_vin *v,
			 struct aic_vin_buf *buf);
};

/* convenience macros */
#define aic_vin_init(v, d, t)   ((struct aic_vin *)(v))->init(v, d, t)
#define aic_vin_destroy(v)      ((struct aic_vin *)(v))->destroy(v)
#define aic_vin_set_attr(v, a)  ((struct aic_vin *)(v))->set_attr(v, a)
#define aic_vin_get_attr(v, a)  ((struct aic_vin *)(v))->get_attr(v, a)
#define aic_vin_start(v)        ((struct aic_vin *)(v))->start(v)
#define aic_vin_stop(v)         ((struct aic_vin *)(v))->stop(v)
#define aic_vin_get_frame(v, b) ((struct aic_vin *)(v))->get_frame(v, b)
#define aic_vin_put_frame(v, b) ((struct aic_vin *)(v))->put_frame(v, b)

int aic_vin_create(struct aic_vin **vin);

#ifdef __cplusplus
}
#endif

#endif /* __AIC_VIDEO_IN_H__ */
