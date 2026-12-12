/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: video process — GE-based scale/rotate/crop/convert implementation
 */

#include "aic_video_process.h"
#include "mpp_ge.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_list.h"
#include <string.h>

#define MAX_GE_PLANES   3

struct ge_frame_info {
	int frame_id;
	int fd[MAX_GE_PLANES];
	int fd_num;
};

struct ge_frame_info_list {
	struct ge_frame_info info;
	struct mpp_list list;
};

struct aic_video_ge_process {
	struct aic_video_process base;
	struct mpp_ge *ge;
	struct mpp_list frame_list;
};

static int get_component_num(enum mpp_pixel_format format)
{
	switch (format) {
	case MPP_FMT_ARGB_8888:
	case MPP_FMT_RGBA_8888:
	case MPP_FMT_RGB_888:
	case MPP_FMT_RGB_565:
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
		loge("no support picture format %d, default argb8888", format);
		return 1;
	}
}

static struct ge_frame_info_list *vp_find_frame(struct mpp_list *head,
						struct mpp_frame *frame,
						int dmabuf_num)
{
	struct ge_frame_info_list *node = NULL, *tmp = NULL;

	if (mpp_list_empty(head))
		return NULL;

	mpp_list_for_each_entry_safe(node, tmp, head, list) {
		if (dmabuf_num == 1) {
			if (node->info.fd[0] == frame->buf.fd[0])
				return node;
		} else if (dmabuf_num == 2) {
			if (node->info.fd[0] == frame->buf.fd[0] &&
			    node->info.fd[1] == frame->buf.fd[1])
				return node;
		} else if (dmabuf_num == 3) {
			if (node->info.fd[0] == frame->buf.fd[0] &&
			    node->info.fd[1] == frame->buf.fd[1] &&
			    node->info.fd[2] == frame->buf.fd[2])
				return node;
		}
	}
	return NULL;
}

static int vp_add_frame_dmabuf(struct aic_video_ge_process *ge_vp,
				  struct mpp_frame *frame)
{
	struct ge_frame_info_list *node;
	int dmabuf_num;
	int i;

	dmabuf_num = get_component_num(frame->buf.format);

	/* already registered ? */
	node = vp_find_frame(&ge_vp->frame_list, frame, dmabuf_num);
	if (node)
		return 0;

	/* first time — add dmabuf and cache */
	node = (struct ge_frame_info_list *)mpp_alloc(sizeof(*node));
	if (!node) {
		loge("mpp_alloc ge_frame_info_list failed");
		return -1;
	}
	memset(node, 0, sizeof(*node));
	mpp_list_init(&node->list);

	node->info.frame_id = frame->id;
	node->info.fd_num = dmabuf_num;
	for (i = 0; i < dmabuf_num; i++) {
		node->info.fd[i] = frame->buf.fd[i];
		if (mpp_ge_add_dmabuf(ge_vp->ge, frame->buf.fd[i])) {
			loge("mpp_ge_add_dmabuf fd[%d]=%d failed",
			     i, frame->buf.fd[i]);
			/* rollback already-added dmabufs */
			for (int j = 0; j < i; j++)
				mpp_ge_rm_dmabuf(ge_vp->ge,
						 frame->buf.fd[j]);
			mpp_free(node);
			return -1;
		}
	}

	mpp_list_add_tail(&node->list, &ge_vp->frame_list);
	logd("frame %d cached, fd_num=%d", frame->id, dmabuf_num);
	return 0;
}

static void vp_frame_to_ge_buf(struct mpp_frame *frame, struct mpp_buf *gbuf)
{
	memset(gbuf, 0, sizeof(*gbuf));
	gbuf->buf_type   = MPP_DMA_BUF_FD;
	gbuf->format     = frame->buf.format;
	gbuf->fd[0]      = frame->buf.fd[0];
	gbuf->fd[1]      = frame->buf.fd[1];
	gbuf->fd[2]      = frame->buf.fd[2];
	gbuf->stride[0]  = frame->buf.stride[0];
	gbuf->stride[1]  = frame->buf.stride[1];
	gbuf->stride[2]  = frame->buf.stride[2];
	gbuf->size.width  = frame->buf.size.width;
	gbuf->size.height = frame->buf.size.height;
	gbuf->crop_en     = frame->buf.crop_en;
	if (frame->buf.crop_en)
		gbuf->crop = frame->buf.crop;
	gbuf->flags       = frame->buf.flags;
}

static int ge_vp_init(struct aic_video_process *vp)
{
	struct aic_video_ge_process *ge_vp = (struct aic_video_ge_process *)vp;

	if (!ge_vp)
		return -1;

	ge_vp->ge = mpp_ge_open();
	if (!ge_vp->ge) {
		loge("mpp_ge_open failed");
		return -1;
	}

	logd("aic_video_process init, ge_mode=%d",
	     mpp_ge_get_mode(ge_vp->ge));
	return 0;
}

static void ge_vp_destroy(struct aic_video_process *vp)
{
	struct aic_video_ge_process *ge_vp = (struct aic_video_ge_process *)vp;
	struct ge_frame_info_list *node = NULL, *tmp = NULL;
	int i;

	if (!ge_vp)
		return;

	/* remove all cached dmabufs */
	mpp_list_for_each_entry_safe(node, tmp, &ge_vp->frame_list, list) {
		mpp_list_del(&node->list);
		for (i = 0; i < node->info.fd_num; i++)
			mpp_ge_rm_dmabuf(ge_vp->ge, node->info.fd[i]);
		mpp_free(node);
	}

	if (ge_vp->ge) {
		mpp_ge_close(ge_vp->ge);
		ge_vp->ge = NULL;
	}

	mpp_free(ge_vp);
	logd("aic_video_process destroyed");
}

static int ge_vp_process(struct aic_video_process *vp,
			 struct mpp_frame *src, struct mpp_frame *dst,
			 unsigned int flags)
{
	struct aic_video_ge_process *ge_vp = (struct aic_video_ge_process *)vp;
	struct ge_bitblt blt;
	int ret;

	if (!ge_vp || !src || !dst)
		return -1;

	if (src->buf.fd[0] <= 0 || dst->buf.fd[0] <= 0) {
		loge("src or dst has no valid dmabuf fd[0]");
		return -1;
	}

	ret = vp_add_frame_dmabuf(ge_vp, src);
	if (ret)
		return ret;
	ret = vp_add_frame_dmabuf(ge_vp, dst);
	if (ret)
		return ret;

	/* set up bitblt */
	memset(&blt, 0, sizeof(blt));
	vp_frame_to_ge_buf(src, &blt.src_buf);
	vp_frame_to_ge_buf(dst, &blt.dst_buf);

	blt.dst_buf.stride[0]  = dst->buf.stride[0];
	blt.dst_buf.stride[1]  = dst->buf.stride[1];
	blt.dst_buf.stride[2]  = dst->buf.stride[2];
	blt.dst_buf.size.width  = dst->buf.size.width;
	blt.dst_buf.size.height = dst->buf.size.height;
	blt.dst_buf.format      = dst->buf.format;
	blt.ctrl.flags = flags;

	ret = mpp_ge_bitblt(ge_vp->ge, &blt);
	if (ret) {
		loge("aic_vp_process(flags=0x%x): bitblt failed %d", flags, ret);
		return ret;
	}

	ret = mpp_ge_emit(ge_vp->ge);
	if (ret) {
		loge("aic_vp_process(flags=0x%x): emit failed %d", flags, ret);
		return ret;
	}

	ret = mpp_ge_sync(ge_vp->ge);
	if (ret)
		loge("aic_vp_process(flags=0x%x): sync failed %d", flags, ret);

	return ret;
}

int aic_vp_create(struct aic_video_process **vp)
{
	struct aic_video_ge_process *ge_vp;

	if (!vp)
		return -1;

	ge_vp = (struct aic_video_ge_process *)mpp_alloc(sizeof(*ge_vp));
	if (!ge_vp) {
		loge("mpp_alloc aic_video_ge_process failed");
		*vp = NULL;
		return -1;
	}
	memset(ge_vp, 0, sizeof(*ge_vp));
	mpp_list_init(&ge_vp->frame_list);

	ge_vp->base.init    = ge_vp_init;
	ge_vp->base.destroy = ge_vp_destroy;
	ge_vp->base.process = ge_vp_process;

	*vp = &ge_vp->base;

	logd("aic_video_process created");
	return 0;
}
