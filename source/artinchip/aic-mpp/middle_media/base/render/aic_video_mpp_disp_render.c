/*
 * Copyright (C) 2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 * Desc: aic_video_render - mpp_disp Backend implementation
 */

#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_mem.h"
#include "mpp_log.h"
#include "aic_render.h"
#include "mpp_disp.h"
#include "dma_allocator.h"
#include "mpp_ge.h"

#define DRM_DEVICE "/dev/dri/card0"

#define DRM_DEVICE_MAX_NUM  4

struct aic_disp_video_render {
	struct aic_video_render base;
	struct mpp_disp_device *dev;
	struct mpp_disp_output *output;
	struct mpp_disp_layer *layer;
	struct mpp_rect disp_rect;
	struct mpp_size screen_size;

	s32 delay_commit;
	s32 enabled;
	s32 layer_id;
	s32 dev_id;
	u32 hw_layer_mask;	/* 0 = auto; else bit i pins to DE layer i */
	struct mpp_buf last_buf;	/* buf of the last rendered frame */
};

/* The copy of the last frame, so it can outlive the decoded buffer */
struct aic_disp_last_frame {
	struct mpp_frame frame;
	s32 enable;
	s32 dma_fd;
};

static struct aic_disp_last_frame g_last_frame = {0};

struct aic_disp_video_device {
	struct mpp_disp_device *dev;
	struct mpp_disp_output *output;
	s32 ref_cnt;
};


struct aic_disp_video_device g_disp_device[DRM_DEVICE_MAX_NUM] = {0};

/**
 * __get_screen_size - Query CRTC mode info via temporary DRM fd
 * @screen_size: Output screen dimensions
 *
 * mpp_disp does not expose CRTC mode info through its public API.
 * Open a temporary DRM fd to query the connector mode.
 */
static s32 __get_screen_size(struct mpp_size *screen_size)
{
	int fd;
	drmModeRes *resources = NULL;
	drmModeConnector *connector = NULL;
	s32 i, count_connectors;

	if (!screen_size)
		return -1;

	fd = open(DRM_DEVICE, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		loge("Failed to open DRM device for screen query: %s", DRM_DEVICE);
		return -1;
	}

	resources = drmModeGetResources(fd);
	if (!resources) {
		loge("Cannot get DRM resources");
		close(fd);
		return -1;
	}

	for (i = 0; i < resources->count_connectors; i++) {
		connector = drmModeGetConnector(fd, resources->connectors[i]);
		if (connector && connector->connection == DRM_MODE_CONNECTED &&
		    connector->count_modes > 0) {
			screen_size->width = connector->modes[0].hdisplay;
			screen_size->height = connector->modes[0].vdisplay;
			drmModeFreeConnector(connector);
			break;
		}
		if (connector) {
			drmModeFreeConnector(connector);
			connector = NULL;
		}
	}
	count_connectors = resources->count_connectors;
	drmModeFreeResources(resources);
	close(fd);

	if (i == count_connectors) {
		loge("No connected connector found for screen size query");
		return -1;
	}

	return 0;
}

static s32 disp_video_render_init(struct aic_video_render *render, s32 layer_id, s32 dev_id)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;
	struct mpp_disp_device *dev = NULL;
	s32 ret;

	if (!disp_render) {
		loge("disp_render is NULL");
		return -1;
	}

	/* Query screen size via temporary DRM fd */
	ret = __get_screen_size(&disp_render->screen_size);
	if (ret < 0) {
		loge("Failed to get screen size");
		return -1;
	}

	/* Create display device */

	if (g_disp_device[dev_id].dev == NULL) {
		dev = mpp_disp_device_create(NULL);
		if (!dev) {
			loge("Failed to create display device");
			g_disp_device[dev_id].dev = NULL;
			return -1;
		}

		/* Create output (auto-select first CRTC) */
		g_disp_device[dev_id].output =
			mpp_disp_output_create(dev, MPP_DISP_FIRST_CRTC);
		if (!g_disp_device[dev_id].output) {
			loge("Failed to create display output");
			mpp_disp_device_destroy(dev);
			g_disp_device[dev_id].dev = NULL;
			return -1;
		}
		g_disp_device[dev_id].dev = dev;
	}
	g_disp_device[dev_id].ref_cnt++;


	/* Create layer */
	disp_render->layer = mpp_disp_layer_create(g_disp_device[dev_id].output);
	if (!disp_render->layer) {
		loge("Failed to create display layer");
		g_disp_device[dev_id].ref_cnt--;
		goto fail;
	}

	/* Initialize display rect to full screen */
	disp_render->disp_rect.x = 0;
	disp_render->disp_rect.y = 0;
	disp_render->disp_rect.width = disp_render->screen_size.width;
	disp_render->disp_rect.height = disp_render->screen_size.height;
	disp_render->enabled = 0;
	disp_render->layer_id = layer_id;
	disp_render->dev_id = dev_id;

	logi("display render initialized: %dx%d, layer_id=%d, layer: %p",
	     disp_render->screen_size.width,
	     disp_render->screen_size.height,
	     layer_id, disp_render->layer);

	return 0;
fail:
	if (g_disp_device[dev_id].ref_cnt == 0) {
		mpp_disp_output_destroy(g_disp_device[dev_id].output);
		mpp_disp_device_destroy(g_disp_device[dev_id].dev);
		g_disp_device[dev_id].output = NULL;
		g_disp_device[dev_id].dev = NULL;
	}
	return -1;
}

static s32 disp_video_render_destroy(struct aic_video_render *render)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	if (!disp_render) {
		loge("disp_render is NULL");
		return -1;
	}

	if (disp_render->layer) {
		mpp_disp_layer_destroy(disp_render->layer);
		disp_render->layer = NULL;
	}

	g_disp_device[disp_render->dev_id].ref_cnt--;
	if (g_disp_device[disp_render->dev_id].ref_cnt == 0) {
		if (g_disp_device[disp_render->dev_id].output)
			mpp_disp_output_destroy(g_disp_device[disp_render->dev_id].output);
		if (g_disp_device[disp_render->dev_id].dev)
			mpp_disp_device_destroy(g_disp_device[disp_render->dev_id].dev);
		g_disp_device[disp_render->dev_id].output = NULL;
		g_disp_device[disp_render->dev_id].dev = NULL;
	}

	mpp_free(disp_render);

	logi("display render destroyed");
	return 0;
}

static s32 disp_video_render_rend(struct aic_video_render *render, struct mpp_frame *mpp_frame)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;
	struct mpp_disp_layer_config config = {0};
	s32 ret;

	if (!disp_render || !mpp_frame) {
		loge("disp_render or mpp_frame is NULL");
		return -1;
	}

	/* Configure layer using the convenience interface */
	config.buf = &mpp_frame->buf;
	config.dst = disp_render->disp_rect;
	config.src.x = mpp_frame->buf.crop.x;
	config.src.y = mpp_frame->buf.crop.y;
	config.src.width = mpp_frame->buf.crop.width;
	config.src.height = mpp_frame->buf.crop.height;
	config.zpos = disp_render->layer_id;
	config.blend_mode = MPP_DISP_BLEND_PREMULTI;
	if (disp_render->hw_layer_mask) {
		u32 mask = disp_render->hw_layer_mask;

		if (mask & (mask - 1))
			logw("hw_layer_mask 0x%x has multiple bits, using lowest group", mask);
		config.flags |= MPP_DISP_CONFIG_PIN_HW_LAYER;
		config.hw_layer_id = __builtin_ctz(mask);
	}

	/* Remember the buf, rend_last_frame() copies it when the stream ends */
	memcpy(&disp_render->last_buf, &mpp_frame->buf, sizeof(struct mpp_buf));

	ret = mpp_disp_layer_configure(disp_render->layer, &config);
	if (ret < 0) {
		loge("Failed to configure display layer: %d", ret);
		return ret;
	}

	/* Submit atomic commit */

	if (!disp_render->delay_commit) {
		ret = mpp_disp_commit(g_disp_device[disp_render->dev_id].output, 0);
		if (ret < 0) {
			loge("Failed to commit display output: %d", ret);
			return ret;
		}
	}
	disp_render->enabled = 1;

	logv("Frame %d rendered via DISP", mpp_frame->id);
	return 0;
}

static s32 disp_get_screen_size(struct aic_video_render *render, struct mpp_size *size)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	if (!disp_render || !size) {
		loge("disp_render or size parameter is NULL");
		return -1;
	}

	size->width = disp_render->screen_size.width;
	size->height = disp_render->screen_size.height;

	return 0;
}

static s32 disp_video_render_set_dis_rect(struct aic_video_render *render, struct mpp_rect *rect)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	if (!disp_render || !rect) {
		loge("disp_render or rect parameter is NULL");
		return -1;
	}

	disp_render->disp_rect.x = rect->x;
	disp_render->disp_rect.y = rect->y;
	disp_render->disp_rect.width = rect->width;
	disp_render->disp_rect.height = rect->height;

	logd("Set display rect: x=%d, y=%d, w=%d, h=%d",
	     rect->x, rect->y, rect->width, rect->height);

	return 0;
}

static s32 disp_video_render_get_dis_rect(struct aic_video_render *render, struct mpp_rect *rect)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	if (!disp_render || !rect) {
		loge("disp_render or rect parameter is NULL");
		return -1;
	}

	rect->x = disp_render->disp_rect.x;
	rect->y = disp_render->disp_rect.y;
	rect->width = disp_render->disp_rect.width;
	rect->height = disp_render->disp_rect.height;

	return 0;
}

static s32 disp_video_render_set_on_off(struct aic_video_render *render, s32 enable)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	disp_render->enabled = enable;
	logd("display render set_on_off: %d", enable);
	if (!enable && disp_render->layer) {
		mpp_disp_layer_unset_property(disp_render->layer, MPP_DISP_PROP_MPP_BUF);
		mpp_disp_commit(g_disp_device[disp_render->dev_id].output, 0);
	}

	return 0;
}

static s32 disp_video_render_get_on_off(struct aic_video_render *render, s32 *enable)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;

	if (!disp_render || !enable) {
		loge("disp_render or enable parameter is NULL");
		return -1;
	}

	*enable = disp_render->enabled;
	return 0;
}

static s32 get_component_num(enum mpp_pixel_format format)
{
	switch (format) {
	case MPP_FMT_ARGB_8888:
	case MPP_FMT_RGBA_8888:
	case MPP_FMT_RGB_888:
	case MPP_FMT_YUV400:
		return 1;
	case MPP_FMT_NV12:
	case MPP_FMT_NV21:
	case MPP_FMT_NV16:
	case MPP_FMT_NV61:
		return 2;
	case MPP_FMT_YUV420P:
	case MPP_FMT_YUV444P:
	case MPP_FMT_YUV422P:
		return 3;
	default:
		loge("no support picture format %d", format);
		return 0;
	}
}

static int disp_video_render_last_frame_alloc(struct mpp_frame *frame)
{
	int dma_fd;

	if (!frame) {
		loge("frame is null");
		return -1;
	}

	dma_fd = dmabuf_device_open();
	if (dma_fd < 0) {
		loge("dmabuf_device_open error dma_fd:%d", dma_fd);
		return -1;
	}

	if (mpp_buf_alloc(dma_fd, &frame->buf) < 0) {
		loge("mpp_buf_alloc frame buf error");
		dmabuf_device_close(dma_fd);
		return -1;
	}

	return dma_fd;
}

static s32 disp_video_render_last_frame_free(struct mpp_frame *frame, int dma_fd)
{
	int i;

	if (!frame || dma_fd <= 0) {
		loge("frame free error frame:%p, dma_fd:%d", frame, dma_fd);
		return -1;
	}

	mpp_buf_free(&frame->buf);
	/* mpp_buf_free() does not clear the fds, avoid closing them twice */
	for (i = 0; i < 3; i++)
		frame->buf.fd[i] = -1;

	dmabuf_device_close(dma_fd);
	return 0;
}

static s32 disp_video_render_last_frame_copy_by_cpu(struct mpp_buf *src_buf,
						    struct mpp_frame *dest_frame)
{
	unsigned char *src_addr = NULL;
	unsigned char *dst_addr = NULL;
	int comp_num, plane_height = 0;
	int plane_size = 0;
	s32 ret = 0;
	int i;

	comp_num = get_component_num(src_buf->format);
	if (comp_num <= 0) {
		loge("unsupported format %d for cpu copy", src_buf->format);
		return -1;
	}

	for (i = 0; i < comp_num; i++) {
		if (i == 0) {
			plane_height = src_buf->size.height;
		} else if (src_buf->format == MPP_FMT_NV12 ||
			   src_buf->format == MPP_FMT_NV21 ||
			   src_buf->format == MPP_FMT_YUV420P) {
			/* Chroma planes are half height */
			plane_height = src_buf->size.height / 2;
		} else {
			plane_height = src_buf->size.height;
		}
		plane_size = src_buf->stride[i] * plane_height;

		/* Sync source buffer cache before reading */
		dmabuf_sync(src_buf->fd[i], CACHE_INVALID);

		src_addr = dmabuf_mmap(src_buf->fd[i], plane_size);
		if (!src_addr) {
			loge("mmap src buffer failed for plane %d", i);
			ret = -1;
			goto cleanup;
		}

		dst_addr = dmabuf_mmap(dest_frame->buf.fd[i], plane_size);
		if (!dst_addr) {
			loge("mmap dst buffer failed for plane %d", i);
			ret = -1;
			goto cleanup;
		}

		memcpy(dst_addr, src_addr, plane_size);

		/* Sync destination buffer cache after writing */
		dmabuf_sync(dest_frame->buf.fd[i], CACHE_FLUSH);

		dmabuf_munmap(src_addr, plane_size);
		dmabuf_munmap(dst_addr, plane_size);
		src_addr = NULL;
		dst_addr = NULL;
	}

	return 0;

cleanup:
	if (src_addr)
		dmabuf_munmap(src_addr, plane_size);
	if (dst_addr)
		dmabuf_munmap(dst_addr, plane_size);
	return ret;
}

static s32 disp_video_render_last_frame_copy(struct mpp_buf *src_buf,
					     struct mpp_frame *dest_frame)
{
	struct mpp_ge *ge = NULL;
	struct ge_bitblt blt;
	int comp_num, ret, i;

	ge = mpp_ge_open();
	if (!ge)
		return disp_video_render_last_frame_copy_by_cpu(src_buf, dest_frame);

	comp_num = get_component_num(src_buf->format);
	memset(&blt, 0, sizeof(struct ge_bitblt));
	memcpy(&blt.src_buf, src_buf, sizeof(struct mpp_buf));
	memcpy(&blt.dst_buf, &dest_frame->buf, sizeof(struct mpp_buf));

	for (i = 0; i < comp_num; i++) {
		mpp_ge_add_dmabuf(ge, src_buf->fd[i]);
		mpp_ge_add_dmabuf(ge, dest_frame->buf.fd[i]);
	}

	ret = mpp_ge_bitblt(ge, &blt);
	if (ret < 0) {
		loge("ge bitblt fail");
		goto exit;
	}

	ret = mpp_ge_emit(ge);
	if (ret < 0) {
		loge("ge emit fail");
		goto exit;
	}

	ret = mpp_ge_sync(ge);
	if (ret < 0)
		loge("ge sync fail");

exit:
	for (i = 0; i < comp_num; i++) {
		mpp_ge_rm_dmabuf(ge, src_buf->fd[i]);
		mpp_ge_rm_dmabuf(ge, dest_frame->buf.fd[i]);
	}

	mpp_ge_close(ge);
	return ret;
}

/* Allocate the copy of the last frame, realloc it if the resolution changed */
static s32 disp_video_render_last_frame_prepare(struct mpp_buf *last_buf,
						struct mpp_frame *frame)
{
	struct mpp_frame cur_frame = {0};

	if (last_buf->size.width <= 0 || last_buf->size.height <= 0) {
		logw("display render has no frame to keep");
		return -1;
	}

	memcpy(&cur_frame.buf, last_buf, sizeof(struct mpp_buf));

	if (!g_last_frame.enable) {
		logi("%s: alloc last frame first time", __func__);
		g_last_frame.dma_fd = disp_video_render_last_frame_alloc(&cur_frame);
		if (g_last_frame.dma_fd < 0) {
			loge("disp_video_render_last_frame_alloc failed");
			return -1;
		}
		memcpy(frame, &cur_frame, sizeof(struct mpp_frame));
	} else if (frame->buf.size.width != cur_frame.buf.size.width ||
		   frame->buf.size.height != cur_frame.buf.size.height) {
		/* The resolution changed, the old copy can not be reused */
		logi("%s: free the old last frame and alloc a new one", __func__);
		disp_video_render_last_frame_free(frame, g_last_frame.dma_fd);
		g_last_frame.dma_fd = disp_video_render_last_frame_alloc(&cur_frame);
		if (g_last_frame.dma_fd < 0) {
			loge("disp_video_render_last_frame_alloc failed");
			memset(frame, 0, sizeof(struct mpp_frame));
			g_last_frame.enable = 0;
			return -1;
		}
		memcpy(frame, &cur_frame, sizeof(struct mpp_frame));
	}

	return 0;
}

static s32 disp_video_render_last_frame_show(struct aic_video_render *render,
					     struct aic_disp_video_render *disp_render,
					     struct mpp_buf *last_buf)
{
	s32 ret;

	ret = disp_video_render_last_frame_prepare(last_buf, &g_last_frame.frame);
	if (ret < 0)
		return ret;

	ret = disp_video_render_last_frame_copy(last_buf, &g_last_frame.frame);
	if (ret < 0) {
		loge("copy the last frame failed");
		return ret;
	}

	ret = disp_video_render_rend(render, &g_last_frame.frame);
	if (ret < 0) {
		loge("render the last frame failed");
		return ret;
	}

	/* rend() skips the commit in delay_commit mode, but the last frame
	 * must be shown right now */
	if (disp_render->delay_commit)
		ret = mpp_disp_commit(g_disp_device[disp_render->dev_id].output, 0);

	logi("last frame show ret :%d.", ret);

	return ret;
}

static s32 disp_video_render_rend_last_frame(struct aic_video_render *render, s32 enable)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;
	s32 ret = 0;

	if (!disp_render) {
		loge("display render is not initialized");
		return -1;
	}

	if (enable) {
		ret = disp_video_render_last_frame_show(render, disp_render,
							&disp_render->last_buf);
		if (ret < 0)
			return ret;
	} else if (g_last_frame.enable) {
		logi("%s: reclaim the last frame", __func__);
		ret = disp_video_render_last_frame_free(&g_last_frame.frame,
							g_last_frame.dma_fd);
		if (ret < 0) {
			loge("disp_video_render_last_frame_free error %d", ret);
			return ret;
		}
		memset(&g_last_frame.frame, 0, sizeof(struct mpp_frame));
		g_last_frame.dma_fd = 0;
	}

	g_last_frame.enable = enable;
	return ret;
}


static s32 disp_video_render_control(struct aic_video_render *render, aic_render_cmd_type_t cmd, void *param)
{
	struct aic_disp_video_render *disp_render = (struct aic_disp_video_render *)render;
	if (!disp_render || !param) {
		return -1;
	}
	if (AIC_RENDER_CMD_DELAY_COMMIT == cmd) {
		disp_render->delay_commit = *(s32 *)param;
	} else if (AIC_RENDER_CMD_HW_LAYER_MASK == cmd) {
		disp_render->hw_layer_mask = *(u32 *)param;
	}
	return 0;
}

s32 aic_video_render_create(struct aic_video_render **render)
{
	struct aic_disp_video_render *disp_render;

	disp_render = mpp_alloc(sizeof(struct aic_disp_video_render));
	if (!disp_render) {
		loge("Failed to allocate display render structure");
		*render = NULL;
		return -1;
	}

	memset(disp_render, 0, sizeof(struct aic_disp_video_render));

	disp_render->base.init = disp_video_render_init;
	disp_render->base.destroy = disp_video_render_destroy;
	disp_render->base.rend = disp_video_render_rend;
	disp_render->base.get_screen_size = disp_get_screen_size;
	disp_render->base.set_dis_rect = disp_video_render_set_dis_rect;
	disp_render->base.get_dis_rect = disp_video_render_get_dis_rect;
	disp_render->base.set_on_off = disp_video_render_set_on_off;
	disp_render->base.get_on_off = disp_video_render_get_on_off;
	disp_render->base.rend_last_frame = disp_video_render_rend_last_frame;
	disp_render->base.control = disp_video_render_control;

	*render = &disp_render->base;

	logi("display video render created successfully");
	return 0;
}
