/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <qi.xu@artinchip.com>
 *  Desc: frame buffer manager
 */

#define LOG_TAG "frame_manager"

#include <string.h>
#include <pthread.h>
#include <stdlib.h>
#include "mpp_mem.h"
#include "ve_buffer.h"
#include "mpp_list.h"
#include "frame_manager.h"
#include "frame_allocator.h"
#include "mpp_frame_allocator.h"
#include "ve.h"
#include "mpp_log.h"

#define MPP_MAX_FRAME_NUM	(18)

/********************* default frame allocator ******************************/
struct def_frame_allocator {
	struct frame_allocator base;
	int dma_fd;
};

int def_alloc_frame_buffer(struct frame_allocator *p, struct mpp_frame* frame,
		int width, int height, enum mpp_pixel_format format)
{
	struct def_frame_allocator* impl = (struct def_frame_allocator*)p;

	frame->buf.size.height = height;
	frame->buf.stride[0] = width;
	frame->buf.format = format;
	return mpp_buf_alloc(impl->dma_fd, &frame->buf);
}

int def_free_frame_buffer(struct frame_allocator *p, struct mpp_frame *frame)
{
	mpp_buf_free(&frame->buf);

	return 0;
}

int def_close_allocator(struct frame_allocator *p)
{
	struct def_frame_allocator* impl = (struct def_frame_allocator*)p;

	dmabuf_free(impl->dma_fd);
	mpp_free(impl);

	return 0;
}

static struct alloc_ops def_ops = {
	.alloc_frame_buffer = def_alloc_frame_buffer,
	.free_frame_buffer = def_free_frame_buffer,
	.close_allocator = def_close_allocator,
};

struct frame_allocator* def_open_allocator()
{
	struct def_frame_allocator* impl =
		(struct def_frame_allocator*)mpp_alloc(sizeof(struct def_frame_allocator));
	if(impl == NULL) {
		return NULL;
	}
	memset(impl, 0, sizeof(struct def_frame_allocator));

	impl->dma_fd = dmabuf_device_open();
	impl->base.ops = &def_ops;

	return &impl->base;
}
/********************* default frame allocator end ******************************/

struct frame_impl {
	struct frame frm;

	int used_by_decoder;
	int used_by_display;
	int displayed;				// the frame has been displayed
	int ref_count;				// ref count of this frame
	struct frame_allocator *allocator;	// external allocator, NULL for default

	int node_id;
	int comp_num;				// the number of component(YUV)
	struct mpp_list list;
};

/*
 * release callback for external allocator frames registered via
 * mpp_frame_import(). mpp_frame is the first member of struct frame,
 * and frm is the first member of struct frame_impl, so the container
 * pointer conversion is safe.
 */
static void ext_frame_release(struct mpp_frame *frame)
{
	struct frame_impl *impl = (struct frame_impl *)frame;

	impl->allocator->ops->free_frame_buffer(impl->allocator, frame);
}

struct frame_manager {
	int frame_count;

	struct frame_allocator *allocator;
	struct frame_impl *frame_node;

	pthread_mutex_t lock;
	int empty_num;				// frame number in empty list
	int render_num;				// frame number in render list
	struct mpp_list empty_list;
	struct mpp_list render_list;
};

static int add_dmabuf(struct frame_impl *frame, int line_stride)
{
	int comp = 0;
	int stride[3] = {0, 0, 0};
	enum mpp_pixel_format pixel_format;
	int i;

	logd("alloc frame buffer");

	if (!frame) {
		return -1;
	}

	pixel_format = frame->frm.mpp_frame.buf.format;

	switch(pixel_format) {
	case MPP_FMT_YUV420P:
		comp = 3;
		stride[0] = line_stride;
		stride[1] = stride[2] = line_stride >> 1;

		break;
	case MPP_FMT_YUV444P:
		comp = 3;
		stride[1] = stride[2] = stride[0] = line_stride;
		break;

	case MPP_FMT_YUV422P:
		comp = 3;
		stride[0] = line_stride;
		stride[1] = stride[2] = line_stride >> 1;
		break;

	case MPP_FMT_NV12:
	case MPP_FMT_NV21:
		comp = 2;
		stride[1] = stride[0] = line_stride;
		break;

	case MPP_FMT_YUV400:
	case MPP_FMT_ABGR_8888:
	case MPP_FMT_ARGB_8888:
	case MPP_FMT_RGBA_8888:
	case MPP_FMT_BGRA_8888:
	case MPP_FMT_BGR_888:
	case MPP_FMT_RGB_888:
	case MPP_FMT_BGR_565:
	case MPP_FMT_RGB_565:
		comp = 1;
		stride[0] = line_stride;
		break;

	default:
		loge("pixel format error, no support pixel_format %d", pixel_format);
		return -1;
	}

	frame->comp_num = comp;

	for (i = 0; i < comp; i++) {
		if (frame->frm.mpp_frame.buf.buf_type == MPP_DMA_BUF_FD) {
			ve_add_dma_buf(frame->frm.mpp_frame.buf.fd[i], &frame->frm.phy_addr[i]);
			frame->frm.mpp_frame.buf.phy_addr[i] = frame->frm.phy_addr[i];
		} else {
			frame->frm.phy_addr[i] = frame->frm.mpp_frame.buf.phy_addr[i];
		}

		frame->frm.mpp_frame.buf.stride[i] = stride[i];
	}

	return 0;
}

static int rm_dmabuf(struct frame_impl *frame)
{
	int i;
	logd("free frame buffer");

	if (!frame) {
		return -1;
	}

	for (i = 0; i < frame->comp_num; i++) {
		if (frame->frm.mpp_frame.buf.buf_type == MPP_DMA_BUF_FD)
			ve_rm_dma_buf(frame->frm.mpp_frame.buf.fd[i], frame->frm.phy_addr[i]);
	}

	return 0;
}

static void print_frame_info(struct frame_manager *fm, const char* func_name)
{
	int i;
	struct frame_impl *frm_impl;

	logd("===== %s frame info empty_num: %d, render_num: %d ====", func_name, fm->empty_num, fm->render_num);
	for(i=0; i<fm->frame_count; i++) {
		frm_impl = &fm->frame_node[i];
		logd("i: %d, used_by_decoder: %d, used_by_disp: %d",
			i, frm_impl->used_by_decoder, frm_impl->used_by_display);
	}
}

struct frame_manager *fm_create(struct frame_manager_init_cfg *init_cfg)
{
	struct frame_manager *frm_manager;
	struct frame_impl *frm_impl;
	int ret, i;

	if (!init_cfg || init_cfg->frame_count <= 0 ||
		init_cfg->width <= 0 || init_cfg->height <= 0)
		return NULL;

	logd("create frame manager");
	logi("frame info: width: %d, height: %d, cnt: %d", init_cfg->width, init_cfg->height, init_cfg->frame_count);

	frm_manager = (struct frame_manager *)mpp_alloc(sizeof(struct frame_manager));
	if (!frm_manager)
		return NULL;

	pthread_mutex_init(&frm_manager->lock, NULL);

	frm_manager->frame_count = init_cfg->frame_count;
	frm_manager->empty_num = init_cfg->frame_count;
	frm_manager->render_num = 0;
	if (frm_manager->frame_count > MPP_MAX_FRAME_NUM) {
		logw("frame manager the max frame count %d < %d", MPP_MAX_FRAME_NUM, frm_manager->frame_count);
		frm_manager->frame_count = MPP_MAX_FRAME_NUM;
		frm_manager->empty_num = MPP_MAX_FRAME_NUM;
	}

	if (init_cfg->allocator)
		frm_manager->allocator = init_cfg->allocator;
	else
		frm_manager->allocator = def_open_allocator();

	frm_manager->frame_node = (struct frame_impl *)mpp_alloc(frm_manager->frame_count * sizeof(struct frame_impl));
	if (!frm_manager->frame_node) {
		loge("alloc %d count frame failed!", frm_manager->frame_count);
		if (init_cfg->allocator == NULL)
			def_close_allocator(frm_manager->allocator);
		mpp_free(frm_manager);
		return NULL;
	}
	memset(frm_manager->frame_node, 0, frm_manager->frame_count * sizeof(struct frame_impl));

	frm_impl = frm_manager->frame_node;
	for (i = 0; i < frm_manager->frame_count; i++) {
		frm_impl->node_id = i;
		frm_impl->used_by_decoder = 0;
		frm_impl->used_by_display = 0;
		frm_impl->ref_count = 0;

		frm_impl->frm.mpp_frame.id = frm_impl->node_id;
		frm_impl->frm.mpp_frame.buf.buf_type = MPP_DMA_BUF_FD;
		frm_impl->frm.mpp_frame.buf.size.width = init_cfg->width;
		frm_impl->frm.mpp_frame.buf.size.height = init_cfg->height;
		frm_impl->frm.mpp_frame.buf.format = init_cfg->pixel_format;

		if (init_cfg->allocator) {
			/* external allocator: keep the legacy path, register into ref table */
			frm_impl->allocator = init_cfg->allocator;
			ret = frm_manager->allocator->ops->alloc_frame_buffer(frm_manager->allocator,
				&frm_impl->frm.mpp_frame,
				init_cfg->stride, init_cfg->height_align, init_cfg->pixel_format);
			if (ret < 0)
				break;
			mpp_frame_import(&frm_impl->frm.mpp_frame, ext_frame_release);
		} else {
			/* default backend through the management layer */
			ret = mpp_frame_alloc(&frm_impl->frm.mpp_frame,
				init_cfg->stride, init_cfg->height_align, init_cfg->pixel_format);
			if (ret < 0)
				break;
			/* fields cleared by mpp_frame_alloc(), restore them */
			frm_impl->frm.mpp_frame.id = frm_impl->node_id;
			frm_impl->frm.mpp_frame.buf.size.width = init_cfg->width;
		}
		add_dmabuf(frm_impl, frm_impl->frm.mpp_frame.buf.stride[0]);

		frm_impl++;
	}

	if (i < frm_manager->frame_count) {
		loge("alloc %d frame buffer failed, only %d frame buffer allocated", frm_manager->frame_count, i);
		/* skip the failed frame, free the allocated ones only */
		i--;
		for (; i >= 0; i--) {
			rm_dmabuf(&frm_manager->frame_node[i]);
			mpp_frame_free(&frm_manager->frame_node[i].frm.mpp_frame);
		}
		if (init_cfg->allocator == NULL)
			def_close_allocator(frm_manager->allocator);
		mpp_free(frm_manager->frame_node);
		mpp_free(frm_manager);
		return NULL;
	}

	mpp_list_init(&frm_manager->empty_list);
	mpp_list_init(&frm_manager->render_list);

	frm_impl = frm_manager->frame_node;
	for (i = 0; i < frm_manager->frame_count; i++) {
		mpp_list_init(&frm_impl->list);
		mpp_list_add_tail(&frm_impl->list, &frm_manager->empty_list);
		frm_impl++;
	}
	logd("create frame manager successful!");

	return frm_manager;
}

int fm_destory(struct frame_manager *fm)
{
	struct frame_impl *frame;
	struct frame_impl *m;
	int i;

	logd("destroy frame manager");

	if (!fm)
		return -1;

	pthread_mutex_lock(&fm->lock);

	if (!mpp_list_empty(&fm->empty_list)) {
		mpp_list_for_each_entry_safe(frame, m, &fm->empty_list, list) {
			mpp_list_del_init(&frame->list);
		}
	}

	if (!mpp_list_empty(&fm->render_list)) {
		mpp_list_for_each_entry_safe(frame, m, &fm->render_list, list) {
			mpp_list_del_init(&frame->list);
		}
	}

	mpp_list_del_init(&fm->empty_list);
	mpp_list_del_init(&fm->render_list);

	pthread_mutex_unlock(&fm->lock);
	pthread_mutex_destroy(&fm->lock);

	frame = fm->frame_node;
	for (i = 0; i < fm->frame_count; i++) {
		rm_dmabuf(frame);
		mpp_frame_free(&frame->frm.mpp_frame);
		frame++;
	}
	fm->allocator->ops->close_allocator(fm->allocator);


	if (fm->frame_node)
		mpp_free(fm->frame_node);

	if (fm)
		mpp_free(fm);

	return 0;
}

int fm_render_get_frame(struct frame_manager *fm, struct mpp_frame *frame)
{
	struct frame_impl *frm_impl;

	logd("frame manager dequeue render mpp frame");

	if (!fm || !frame)
		return -1;

	pthread_mutex_lock(&fm->lock);

	frm_impl = mpp_list_first_entry_or_null(&fm->render_list, struct frame_impl, list);
	if(!frm_impl) {
		logw("frame manager dequeue mpp frame failed!");
		pthread_mutex_unlock(&fm->lock);
		return -1;
	}

	mpp_list_del_init(&frm_impl->list);
	frm_impl->used_by_display = 1;

	memcpy(frame, &frm_impl->frm.mpp_frame, sizeof(struct mpp_frame));

	fm->render_num--;
	pthread_mutex_unlock(&fm->lock);

	return 0;
}

int fm_render_put_frame(struct frame_manager* fm, struct mpp_frame *frame)
{
	struct frame_impl *frm_impl;
	int id;

	logd("frame manager enqueue empty mpp frame");

	if (!fm || !frame)
		return -1;

	pthread_mutex_lock(&fm->lock);

	id = frame->id;
	if (id < 0 || id >= fm->frame_count) {
		pthread_mutex_unlock(&fm->lock);
		loge("frame manager enqueue empty mpp frame id %d failed!", id);
		return -1;
	}

	frm_impl = &fm->frame_node[id];
	frm_impl->used_by_display = 0;
	frm_impl->displayed = 1;

	frm_impl->ref_count--;
	if (frm_impl->ref_count == 0) {
		mpp_list_del_init(&frm_impl->list);
		mpp_list_add_tail(&frm_impl->list, &fm->empty_list);
		fm->empty_num ++;
		frm_impl->used_by_decoder = 0;
		frm_impl->used_by_display = 0;
	}

	if(frm_impl->ref_count < 0) {
		loge("error: frame ref_count: %d, id: %d", frm_impl->ref_count, frm_impl->node_id);
	}

	pthread_mutex_unlock(&fm->lock);

	return 0;
}

int fm_decoder_put_frame(struct frame_manager* fm, struct frame *frame)
{
	struct frame_impl *frm_impl = (struct frame_impl *)frame;

	if (!fm || !frm_impl)
		return -1;

	logd("fm_decoder_put_frame, ref_count: %d, displayed: %d", frm_impl->ref_count, frm_impl->displayed);

	pthread_mutex_lock(&fm->lock);

	frm_impl->ref_count--;

	//if ref_count=0 and displayed, add this frame to empty list
	if (frm_impl->ref_count == 0 && frm_impl->displayed) {
		mpp_list_del_init(&frm_impl->list);
		mpp_list_add_tail(&frm_impl->list, &fm->empty_list);
		fm->empty_num ++;
		frm_impl->used_by_decoder = 0;
		frm_impl->used_by_display = 0;
	}

	if(frm_impl->ref_count < 0) {
		loge("error: frame ref_count: %d, id: %d", frm_impl->ref_count, frm_impl->node_id);
	}

	pthread_mutex_unlock(&fm->lock);

	return 0;
}

struct frame *fm_decoder_get_frame(struct frame_manager *fm)
{
	struct frame_impl *frm_impl;

	logd("fm_decoder_get_frame");

	if (!fm)
		return NULL;

	pthread_mutex_lock(&fm->lock);

	frm_impl = mpp_list_first_entry_or_null(&fm->empty_list, struct frame_impl, list);
	if(!frm_impl) {
		pthread_mutex_unlock(&fm->lock);
		return NULL;
	}

	mpp_list_del_init(&frm_impl->list);
	frm_impl->used_by_decoder = 1;
	frm_impl->displayed = 0;
	frm_impl->ref_count++;
	fm->empty_num --;
	pthread_mutex_unlock(&fm->lock);

	// reset flags
	frm_impl->frm.mpp_frame.flags = 0;
	logi("fm_decoder_get_frame end, empty_num: %d", fm->empty_num);
	return (struct frame *)frm_impl;
}

int fm_decoder_frame_to_render(struct frame_manager *fm, struct frame *frame, int display)
{
	struct frame_impl *frm_impl = (struct frame_impl *)frame;

	logd("fm_decoder_frame_to_render, display: %d", display);

	if (!fm || !frm_impl)
		return -1;

	pthread_mutex_lock(&fm->lock);

	if(display) {
		// add this frame to render list
		mpp_list_del_init(&frm_impl->list);
		mpp_list_add_tail(&frm_impl->list, &fm->render_list);
		frm_impl->ref_count++;
		fm->render_num++;
	} else {
		// discard this frame, and add it to empty list if ref_count=0 (not be used by refrence)
		frm_impl->displayed = 1;
		if (frm_impl->ref_count == 0) {
			mpp_list_del_init(&frm_impl->list);
			mpp_list_add_tail(&frm_impl->list, &fm->empty_list);
			fm->empty_num ++;
			frm_impl->used_by_decoder = 0;
			frm_impl->used_by_display = 0;
		}
	}

	if(frm_impl->ref_count < 0) {
		loge("error: frame ref_count: %d, id: %d", frm_impl->ref_count, frm_impl->node_id);
	}

	pthread_mutex_unlock(&fm->lock);

	return 0;
}


int fm_decoder_reclaim_all_used_frame(struct frame_manager *fm)
{
	int i;
	struct frame_impl *frm_impl;

	if (!fm)
		return -1;

	pthread_mutex_lock(&fm->lock);

	for (i = 0; i < fm->frame_count; i++) {
		frm_impl = &fm->frame_node[i];
		logd("frame ref_count: %d, id: %d, used_by_decoder: %d", frm_impl->ref_count,
			frm_impl->node_id, frm_impl->used_by_decoder);
		if (frm_impl->used_by_decoder) {
			mpp_list_del_init(&frm_impl->list);
			mpp_list_add_tail(&frm_impl->list, &fm->empty_list);
			fm->empty_num++;
			frm_impl->used_by_decoder = 0;
			frm_impl->used_by_display = 0;
			frm_impl->displayed = 1;
			frm_impl->ref_count = 0;
		}
	}

	pthread_mutex_unlock(&fm->lock);

	return 0;
}

struct frame *fm_get_frame_by_id(struct frame_manager *fm, int id)
{
	struct frame_impl *frm_impl;

	logd("frame manager get frame by id");

	if (!fm)
		return NULL;

	if (id < 0 || id >= fm->frame_count) {
		loge("frame manager get frame by id %d failed!", id);
		return NULL;
	}

	frm_impl = &fm->frame_node[id];

	return (struct frame *)frm_impl;
}

int fm_get_empty_frame_num(struct frame_manager *fm)
{
	if (!fm)
		return -1;
	print_frame_info(fm, __FUNCTION__);
	return fm->empty_num;
}

int fm_get_render_frame_num(struct frame_manager *fm)
{
	if (!fm)
		return -1;
	return fm->render_num;
}

int fm_get_free_frame_num(struct frame_manager *fm)
{
	if (!fm)
		return -1;
	return fm->empty_num;
}

/*
 * Dump the frame manager state, used when the VE times out. The list walk is
 * bounded and validates every pointer against the node array, so a corrupted
 * list is reported instead of making the dump crash.
 */
void fm_dump_state(struct frame_manager *fm)
{
	struct mpp_list *head, *pos;
	unsigned long base, end;
	int i, n;

	if (!fm)
		return;

	printf("====> frame manager: count %d, empty_num %d, render_num %d\n",
		fm->frame_count, fm->empty_num, fm->render_num);
	if (!fm->frame_node || fm->frame_count <= 0)
		return;

	base = (unsigned long)&fm->frame_node[0].list;
	end = base + (unsigned long)fm->frame_count *
		sizeof(struct frame_impl);

	pthread_mutex_lock(&fm->lock);
	for (i = 0; i < 2; i++) {
		head = i ? &fm->render_list : &fm->empty_list;
		printf("  %s list:", i ? "render" : "empty");
		pos = head->next;
		for (n = 0; pos != head && n <= fm->frame_count; n++) {
			struct frame_impl *node;

			if ((unsigned long)pos < base ||
			    (unsigned long)pos >= end) {
				printf(" !!BAD PTR %p", pos);
				break;
			}
			node = mpp_list_entry(pos, struct frame_impl, list);
			printf(" %d(rc %d,ud %d,udisp %d,disp %d)%s",
			       node->node_id, node->ref_count,
			       node->used_by_decoder, node->used_by_display,
			       node->displayed,
			       node->ref_count > 0 ? "!! " : " ");
			pos = pos->next;
		}
		if (pos != head)
			printf(" !!LOOP/TOO LONG");
		printf("\n");
	}
	pthread_mutex_unlock(&fm->lock);

	for (i = 0; i < fm->frame_count; i++) {
		struct frame_impl *node = &fm->frame_node[i];

		printf("  node %2d: id %2d rc %2d ud %d udisp %d disp %d\n",
		       i, node->frm.mpp_frame.id, node->ref_count,
		       node->used_by_decoder, node->used_by_display,
		       node->displayed);
	}
}

/*
 * Reset the frame manager to its initial state.
 *
 * Every node is normalized and the empty list is rebuilt from the real node
 * state, the counters are recomputed instead of being forced to frame_count.
 * A frame that is still leased by the display (ref_count > 0 and
 * used_by_display set) is kept out of the empty list: the display returns it
 * later through fm_render_put_frame(), which then puts it back and updates
 * empty_num, so the counters stay consistent.
 */
int fm_reset(struct frame_manager *fm)
{
	struct frame_impl *node;
	int i, empty = 0, held = 0;

	if (!fm)
		return -1;

	pthread_mutex_lock(&fm->lock);

	mpp_list_init(&fm->empty_list);
	mpp_list_init(&fm->render_list);

	for (i = 0; i < fm->frame_count; i++) {
		node = &fm->frame_node[i];
		node->frm.mpp_frame.flags = 0;
		mpp_list_init(&node->list);

		if (node->ref_count > 0 && node->used_by_display) {
			/* still used by the display, it will be returned later */
			node->used_by_decoder = 0;
			held++;
			printf("fm_reset: frame %d still used by display, ref_count %d\n",
			     node->node_id, node->ref_count);
			continue;
		}

		if (node->ref_count != 0)
			loge("fm_reset: frame %d, force ref_count %d to 0",
			     node->node_id, node->ref_count);

		node->ref_count = 0;
		node->used_by_decoder = 0;
		node->used_by_display = 0;
		node->displayed = 0;
		mpp_list_add_tail(&node->list, &fm->empty_list);
		empty++;
	}

	fm->empty_num = empty;
	fm->render_num = 0;

	pthread_mutex_unlock(&fm->lock);

	logd("frame manager reset: %d empty, %d still used by display",
	     empty, held);
	return 0;
}
