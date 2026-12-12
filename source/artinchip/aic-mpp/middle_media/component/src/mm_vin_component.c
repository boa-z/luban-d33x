/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: middle media vin component
 */

#include "mm_vin_component.h"
#include "aic_message.h"
#include "aic_osd.h"
#include "aic_video_process.h"
#include "dma_allocator.h"
#include "mpp_comm.h"
#include "mpp_frame_allocator.h"
#include "mpp_ge.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"
#include "mpp_thread.h"
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#define VIN_FRAME_NODE_NUM     2
#define VIN_DEV_NUM_MAX        4

struct vin_frame_node {
	struct mm_frame frame;
	int is_conv;
	struct mpp_list list;
};

typedef struct mm_vin_frame_info {
	u32 recv_ok_num;
	u32 recv_fail_num;
	u32 send_ok_num;
	u32 send_fail_num;
	u32 osd_ok_num;
	u32 osd_fail_num;
} mm_vin_frame_info;

typedef struct mm_vin_perf_info {
	s64 tm_start;
	s64 tm_end;
	s64 tm_last;
	s64 tm_total;
	s64 tm_max;
	u32 total_cnt;
} mm_vin_perf_info;

struct vin_conv {
	struct aic_video_process *vp;
	struct vin_frame_node nodes[VIN_FRAME_NODE_NUM];
	struct mpp_list free_list;
	struct mpp_list processed_list;
	int enabled;
};

struct vin_dev {
	struct vin_frame_node frame_nodes[VIN_FRAME_NODE_NUM];
	struct mpp_list empty_list;
	struct mpp_list ready_list;
	struct mpp_list processed_list;
	struct aic_osd *osd;
	int frame_w;
	int frame_h;
	struct vin_conv conv;
};

typedef struct mm_vin_data {
	MM_STATE_TYPE state;
	pthread_mutex_t state_lock;
	mm_callback *p_callback;
	void *p_app_data;
	mm_handle h_self;

	int dev_num;
	struct vin_dev dev[VIN_DEV_NUM_MAX];

	mm_param_port_def out_port_def;
	mm_bind_info out_port_bind;

	mpp_thread_t thread_handle;
	struct aic_message_queue msg;
	pthread_mutex_t frame_lock;

	/* perf */
	mm_vin_frame_info frame_info[VIN_DEV_NUM_MAX];
	mm_vin_perf_info perf[VIN_DEV_NUM_MAX];
	MM_BOOL debug_en;
} mm_vin_data;

static void mm_vin_component_thread(void *p_thread_data);
static void mm_vin_show_debug_info(mm_vin_data *p_vin_data);

static int vin_conv_frame_alloc(struct vin_conv *conv, struct mm_frame *dst,
			      int width, int height)
{
	struct mpp_frame *fr = &dst->mpp_frame;
	int aw = MPP_ALIGN_UP(width, 16);
	int ah = MPP_ALIGN_UP(height, 16);
	int y_size, uv_size;

	if (mpp_frame_alloc(fr, aw, ah, MPP_FMT_NV12) < 0) {
		loge("vin: alloc %dx%d NV12 frame failed", aw, ah);
		memset(dst, 0, sizeof(*dst));
		return -1;
	}

	fr->buf.crop_en = 1;
	fr->buf.crop.x = 0;
	fr->buf.crop.y = 0;
	fr->buf.crop.width = width;
	fr->buf.crop.height = height;

	y_size = fr->buf.stride[0] * fr->buf.size.height;
	uv_size = fr->buf.stride[1] * (fr->buf.size.height / 2);

	dst->vaddr[0] = dmabuf_mmap(fr->buf.fd[0], y_size);
	dst->vaddr[1] = dmabuf_mmap(fr->buf.fd[1], uv_size);
	if (!dst->vaddr[0] || !dst->vaddr[1]) {
		loge("vin: mmap NV12 frame failed");
		if (dst->vaddr[0])
			dmabuf_munmap(dst->vaddr[0], y_size);
		mpp_frame_free(fr);
		memset(dst, 0, sizeof(*dst));
		return -1;
	}

	return 0;
}

static void vin_conv_frame_free(struct mm_frame *dst)
{
	struct mpp_frame *fr = &dst->mpp_frame;
	int y_size = fr->buf.stride[0] * fr->buf.size.height;
	int uv_size = fr->buf.stride[1] * (fr->buf.size.height / 2);

	if (dst->vaddr[0])
		dmabuf_munmap(dst->vaddr[0], y_size);
	if (dst->vaddr[1])
		dmabuf_munmap(dst->vaddr[1], uv_size);

	if (dst->vaddr[0])
		mpp_frame_free(fr);

	memset(dst, 0, sizeof(*dst));
}

static void vin_conv_deinit(struct vin_conv *conv)
{
	int i;

	for (i = 0; i < VIN_FRAME_NODE_NUM; i++)
		vin_conv_frame_free(&conv->nodes[i].frame);

	mpp_list_init(&conv->free_list);
	mpp_list_init(&conv->processed_list);

	if (conv->vp) {
		aic_vp_destroy(conv->vp);
		conv->vp = NULL;
	}
	conv->enabled = 0;
}

static int vin_conv_init(struct vin_conv *conv, int format, int width, int height)
{
	struct vin_frame_node *node;
	int ret = 0, i;

	if (width <= 0 || height <= 0)
		return -1;

	conv->enabled = 0;
	mpp_list_init(&conv->free_list);
	mpp_list_init(&conv->processed_list);

	if (format != MPP_FMT_NV16 && format != MPP_FMT_NV61)
		return 0;

	ret = aic_vp_create(&conv->vp);
	if (ret < 0) {
		loge("vin: aic_vp_create failed");
		goto fail;
	}
	ret = aic_vp_init(conv->vp);
	if (ret < 0) {
		loge("vin: aic_vp_init failed");
		goto fail;
	}

	for (i = 0; i < VIN_FRAME_NODE_NUM; i++) {
		node = &conv->nodes[i];
		node->is_conv = 1;
		mpp_list_init(&node->list);

		ret = vin_conv_frame_alloc(conv, &node->frame, width, height);
		if (ret < 0) {
			loge("vin: alloc conv buffer %d failed.", i);
			goto fail;
		}
		mpp_list_add_tail(&node->list, &conv->free_list);
	}

	conv->enabled = 1;
	return 0;

fail:
	vin_conv_deinit(conv);
	return -1;
}

static int vin_check_do_conv(struct vin_conv *conv, struct vin_frame_node *node)
{
	if (conv->enabled &&
	    (node->frame.mpp_frame.buf.format == MPP_FMT_NV16 ||
	     node->frame.mpp_frame.buf.format == MPP_FMT_NV61))
		return 1;

	return 0;
}

static int vin_conv_process(struct vin_conv *conv, struct vin_frame_node *node,
			    struct mm_frame *src)
{
	struct mpp_frame *sf = &src->mpp_frame;
	struct mm_frame *dst = &node->frame;
	struct mpp_frame *df = &dst->mpp_frame;
	int src_w, src_h;

	src_w = sf->buf.crop_en ? sf->buf.crop.width : sf->buf.size.width;
	src_h = sf->buf.crop_en ? sf->buf.crop.height : sf->buf.size.height;
	if (src_w != df->buf.crop.width || src_h != df->buf.crop.height) {
		loge("vin: conv size mismatch, src %dx%d, dst %dx%d",
		     src_w, src_h, df->buf.crop.width, df->buf.crop.height);
		return -1;
	}

	df->id = sf->id;
	df->pts = sf->pts;
	df->flags = sf->flags;
	dst->dev_id = src->dev_id;
	dst->chn_id = src->chn_id;

	if (aic_vp_process(conv->vp, sf, df, MPP_ROTATION_0) < 0) {
		loge("vin: NV16 -> NV12 failed, src fd %d/%d, dst fd %d/%d",
		     sf->buf.fd[0], sf->buf.fd[1],
		     df->buf.fd[0], df->buf.fd[1]);
		return -1;
	}

	mpp_frame_sync(df, CACHE_INVALID);
	return 0;
}

static void vin_giveback_ready_frame(mm_vin_data *p_vin_data,
				 struct vin_frame_node *node)
{
	int id = node->frame.dev_id;
	mm_buffer mbuf = {0};

	if (p_vin_data->p_callback && p_vin_data->p_callback->giveback_buffer) {
		memcpy(&mbuf.frame, &node->frame, sizeof(struct mm_frame));
		mbuf.size = sizeof(struct mm_frame);
		mbuf.type = MM_BUFFER_DATA_FRAME;
		p_vin_data->p_callback->giveback_buffer(p_vin_data->h_self,
							p_vin_data->p_app_data,
							&mbuf);
	}

	/* The capture node was already dequeued from ready_list */
	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_add_tail(&node->list, &p_vin_data->dev[id].empty_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
}

static s32 mm_vin_set_user_osd(mm_vin_data *p_vin_data, mm_param_osd *osd)
{
	s32 ret = MM_ERROR_NONE;
	s32 id, enable, i;

	if (!p_vin_data || !osd)
		return MM_ERROR_NULL_POINTER;

	if (osd->id + AIC_OSD_ID_USER > AIC_OSD_MAX_REGIONS)
		return MM_ERROR_BAD_PARAMETER;

	id = osd->id + AIC_OSD_ID_USER;
	enable = osd->enable;

	for (i = 0; i < p_vin_data->dev_num; i++) {
		if (!p_vin_data->dev[i].osd)
			continue;
		if (enable == MM_FALSE) {
			aic_osd_enable_region(p_vin_data->dev[i].osd, id, enable);
		} else {
			aic_osd_set_region(p_vin_data->dev[i].osd, id,
					   osd->x, osd->y, osd->text);
			aic_osd_enable_region(p_vin_data->dev[i].osd, id, enable);
		}
	}
	return ret;
}

static s32 mm_vin_set_command(mm_handle h_component, MM_COMMAND_TYPE cmd,
			      u32 param1, void *p_cmd_data)
{
	struct aic_message msg = {0};
	mm_vin_data *p_vin_data;
	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);
	msg.message_id = cmd;
	msg.param = param1;
	msg.data_size = 0;

	aic_msg_put(&p_vin_data->msg, &msg);
	return MM_ERROR_NONE;
}

static s32 mm_vin_get_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				void *p_param)
{
	mm_vin_data *p_vin_data;
	s32 error = MM_ERROR_NONE;
	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == VIN_PORT_OUT_INDEX) {
			memcpy(port, &p_vin_data->out_port_def,
			       sizeof(mm_param_port_def));
		} else {
			error = MM_ERROR_BAD_PARAMETER;
		}
		break;
	}
	default:
		error = MM_ERROR_UNSUPPORT;
		break;
	}

	return error;
}

static s32 mm_vin_set_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				void *p_param)
{
	mm_vin_data *p_vin_data;
	s32 ret = MM_ERROR_NONE;

	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);
	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == VIN_PORT_OUT_INDEX)
			memcpy(&p_vin_data->out_port_def, port,
			       sizeof(mm_param_port_def));
		break;
	}

	case MM_INDEX_PARAM_PRINT_DEBUG_INFO: {
		p_vin_data->debug_en = ((mm_param_u32 *)p_param)->u32;
		mm_vin_show_debug_info(p_vin_data);
		break;
	}

	case MM_INDEX_PARAM_VIDEO_OSD_SET: {
		ret = mm_vin_set_user_osd(p_vin_data, (mm_param_osd *)p_param);
		break;
	}

	case MM_INDEX_PARAM_DEV_NUM: {
		int num = ((mm_param_u32 *)p_param)->u32;
		if (num > 0 && num <= VIN_DEV_NUM_MAX)
			p_vin_data->dev_num = num;
		break;
	}

	default:
		break;
	}

	return ret;
}

static s32 mm_vin_get_config(mm_handle h_component, MM_INDEX_TYPE index,
			     void *p_config)
{
	return MM_ERROR_NONE;
}

static s32 mm_vin_set_config(mm_handle h_component, MM_INDEX_TYPE index,
			     void *p_config)
{
	return MM_ERROR_NONE;
}

static s32 mm_vin_process_state(mm_handle h_component,
				    MM_STATE_TYPE *p_state)
{
	mm_vin_data *p_vin_data;
	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);

	pthread_mutex_lock(&p_vin_data->state_lock);
	*p_state = p_vin_data->state;
	pthread_mutex_unlock(&p_vin_data->state_lock);
	return MM_ERROR_NONE;
}

static s32 mm_vin_bind_request(mm_handle h_comp, u32 port,
			       mm_handle h_bind_port, u32 bind_port)
{
	mm_vin_data *p_vin_data;

	p_vin_data = (mm_vin_data *)(((mm_component *)h_comp)->p_comp_private);
	if (p_vin_data->state != MM_STATE_LOADED) {
		loge("Component is not in MM_STATE_LOADED");
		return MM_ERROR_INVALID_STATE;
	}
	if (port != VIN_PORT_OUT_INDEX) {
		loge("component can not find port :%d", port);
		return MM_ERROR_BAD_PARAMETER;
	}

	if (NULL == h_bind_port && 0 == bind_port) {
		p_vin_data->out_port_bind.flag = MM_FALSE;
		p_vin_data->out_port_bind.bind_port_index = bind_port;
		p_vin_data->out_port_bind.p_bind_comp = h_bind_port;
		return MM_ERROR_NONE;
	}

	p_vin_data->out_port_bind.bind_port_index = bind_port;
	p_vin_data->out_port_bind.p_bind_comp = h_bind_port;
	p_vin_data->out_port_bind.flag = MM_TRUE;

	return MM_ERROR_NONE;
}

/* component method: venc releases a frame, recycle the matching node */
static s32 mm_vin_giveback_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
	struct vin_frame_node *iter, *tmp;
	mm_vin_data *p_vin_data;
	struct mpp_frame *frame;
	mm_buffer mbuf = {0};
	int id, found = 0;

	if (!h_component || !p_buffer)
		return -1;

	frame = (struct mpp_frame *)&p_buffer->frame.mpp_frame;
	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);

	id = p_buffer->frame.dev_id;
	if (id < 0 || id >= p_vin_data->dev_num)
		id = 0;

	pthread_mutex_lock(&p_vin_data->frame_lock);

	/* 1. conv frame: giveback to free list*/
	if (p_vin_data->dev[id].conv.enabled) {
		mpp_list_for_each_entry_safe(iter, tmp,
					     &p_vin_data->dev[id].conv.processed_list, list) {
			if (iter->frame.mpp_frame.id == frame->id) {
				mpp_list_del(&iter->list);
				mpp_list_add_tail(&iter->list,
						&p_vin_data->dev[id].conv.free_list);
				break;
			}
		}
		pthread_mutex_unlock(&p_vin_data->frame_lock);
		return 0;
	}


	/* 2. vin frame: giveback to the user */
	mpp_list_for_each_entry_safe(iter, tmp,
				     &p_vin_data->dev[id].processed_list, list) {
		logd("iter.frame.id:%d, frame->id:%d", iter->frame.mpp_frame.id, frame->id);
		if (iter->frame.mpp_frame.id == frame->id) {
			mpp_list_del(&iter->list);
			mpp_list_add_tail(&iter->list, &p_vin_data->dev[id].empty_list);
			found = 1;
			break;
		}
	}
	pthread_mutex_unlock(&p_vin_data->frame_lock);

	if (found) {
		if (!p_vin_data->p_callback ||
		    !p_vin_data->p_callback->giveback_buffer) {
			loge("p_callback is null.");
			return -1;
		}
		/* giveback frame to user to queue buf */
		logd("giveback frame to user, frame->id:%d", frame->id);
		memcpy(&mbuf.frame.mpp_frame, frame, sizeof(struct mpp_frame));
		mbuf.frame.dev_id = p_buffer->frame.dev_id;
		mbuf.size = sizeof(struct mm_frame);
		mbuf.type = MM_BUFFER_DATA_FRAME;
		return p_vin_data->p_callback->giveback_buffer(
			p_vin_data->h_self, p_vin_data->p_app_data, &mbuf);
	} else {
		loge("giveback: frame id=%d not found in processed_list", frame->id);
	}

	return found ? 0 : -1;
}

static s32 mm_vin_set_callback(mm_handle h_component, mm_callback *p_callback,
			       void *p_app_data)
{
	mm_vin_data *p_vin_data;
	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);
	p_vin_data->p_callback = p_callback;
	p_vin_data->p_app_data = p_app_data;
	return MM_ERROR_NONE;
}

static void vin_list_show(struct mpp_list *head)
{
	struct vin_frame_node *node = NULL;
	char bufs[48] = { 0 };
	int len = 0;
	u32 cnt = 0;

	mpp_list_for_each_entry(node, head, list)
		len += snprintf(bufs + len, sizeof(bufs) - len, "%s%d",
				cnt++ ? " " : "", node->frame.mpp_frame.id);

	printf("[%-3s](%u)   ", bufs, cnt);
}

static void mm_vin_show_perf(mm_vin_data *p_vin_data, int id)
{
	s64 tm_cal_period, tm_cur_osd;
	mm_vin_perf_info *perf;

	if (!p_vin_data->debug_en || id >= VIN_DEV_NUM_MAX)
		return;

	perf = &p_vin_data->perf[id];
	tm_cur_osd = perf->tm_end - perf->tm_start;
	tm_cal_period = perf->tm_start - perf->tm_last;
	perf->tm_max = tm_cur_osd > perf->tm_max ? tm_cur_osd : perf->tm_max;
	perf->tm_total += tm_cur_osd;
	perf->total_cnt++;
	if (tm_cal_period >= MM_MEDIA_PERF_PERIOD_TIME) {
		printf("vin[%d] osd perf info:\n", id);
		printf("\tAvgOsdTm(us)    FPS    Count    Period(ms)    MaxOsdTm(us)\n");
		printf("\t%12ld    %3ld    %5u    %10ld    %11ld\n\n",
		       perf->tm_total / perf->total_cnt,
		       perf->total_cnt * 1000000 / tm_cal_period,
		       perf->total_cnt, tm_cal_period / 1000,
		       perf->tm_max);

		perf->total_cnt = 0;
		perf->tm_total = 0;
		perf->tm_last = perf->tm_start;
	}
}

static void mm_vin_show_debug_info(mm_vin_data *p_vin_data)
{
	s32 i;
	if (!p_vin_data->debug_en)
		return;

	printf("**************************Vin comp info***************************\n");
	printf("\nIn:     recv_ok    recv_fail\n");
	for (i = 0; i < p_vin_data->dev_num; i++) {
		printf("chn%d:   %7u    %9u\n",
		       i, p_vin_data->frame_info[i].recv_ok_num,
		       p_vin_data->frame_info[i].recv_fail_num);
	}
	printf("\nOSD:    osd_ok    osd_fail\n");
	for (i = 0; i < p_vin_data->dev_num; i++) {
		printf("chn%d:   %6u    %8u\n",
		       i, p_vin_data->frame_info[i].osd_ok_num,
		       p_vin_data->frame_info[i].osd_fail_num);
	}

	printf("\nOut:    send_ok    send_fail\n");
	for (i = 0; i < p_vin_data->dev_num; i++) {
		printf("chn%d:   %7u    %9u\n",
		       i, p_vin_data->frame_info[i].send_ok_num,
		       p_vin_data->frame_info[i].send_fail_num);
	}

	printf("\nList:    %-11s%-7s%s\n", "Empty", "Ready", "Processed");
	for (i = 0; i < p_vin_data->dev_num; i++) {
		printf("chn%d: ", i);
		vin_list_show(&p_vin_data->dev[i].empty_list);
		vin_list_show(&p_vin_data->dev[i].ready_list);
		vin_list_show(&p_vin_data->dev[i].processed_list);
		printf("\n");
	}
	printf("\nConv:    %-11s%s\n", "Free", "Processed");
	for (i = 0; i < p_vin_data->dev_num; i++) {
		printf("chn%d: ", i);
		vin_list_show(&p_vin_data->dev[i].conv.free_list);
		vin_list_show(&p_vin_data->dev[i].conv.processed_list);
		printf("\n");
	}
	printf("state: %s\n", mm_component_sta_to_str(p_vin_data->state));
}

static struct vin_frame_node *vin_dequeue_empty(mm_vin_data *p_vin_data, int d)
{
	struct vin_frame_node *node = NULL;

	pthread_mutex_lock(&p_vin_data->frame_lock);
	if (!mpp_list_empty(&p_vin_data->dev[d].empty_list)) {
		node = mpp_list_first_entry(&p_vin_data->dev[d].empty_list,
					    struct vin_frame_node, list);
		mpp_list_del(&node->list);
	}
	pthread_mutex_unlock(&p_vin_data->frame_lock);
	return node;
}

static void vin_enqueue_ready(mm_vin_data *p_vin_data,
			      struct vin_frame_node *node)
{
	struct aic_message msg = {0};
	int id = node->frame.dev_id;

	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_add_tail(&node->list, &p_vin_data->dev[id].ready_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);

	msg.message_id = MM_COMMAND_NOPS;
	msg.data_size = 0;
	aic_msg_put(&p_vin_data->msg, &msg);
}

static void vin_enqueue_processed(mm_vin_data *p_vin_data,
				  struct vin_frame_node *node)
{
	int id = node->frame.dev_id;

	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_add_tail(&node->list, &p_vin_data->dev[id].processed_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
}

static struct vin_frame_node *vin_wait_dequeue_ready(mm_vin_data *p_vin_data, int id)
{
	struct vin_frame_node *node = NULL;

	pthread_mutex_lock(&p_vin_data->frame_lock);
	if (mpp_list_empty(&p_vin_data->dev[id].ready_list)) {
		pthread_mutex_unlock(&p_vin_data->frame_lock);
		return NULL;
	}
	node = mpp_list_first_entry(&p_vin_data->dev[id].ready_list,
				    struct vin_frame_node, list);
	mpp_list_del(&node->list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
	return node;
}

/* ── Converted-frame pool (second list, only when conversion is enabled) ── */

static struct vin_frame_node *vin_conv_dequeue_free(mm_vin_data *p_vin_data, int d)
{
	struct vin_frame_node *node = NULL;

	pthread_mutex_lock(&p_vin_data->frame_lock);
	if (!mpp_list_empty(&p_vin_data->dev[d].conv.free_list)) {
		node = mpp_list_first_entry(&p_vin_data->dev[d].conv.free_list,
					    struct vin_frame_node, list);
		mpp_list_del(&node->list);
	}
	pthread_mutex_unlock(&p_vin_data->frame_lock);
	return node;
}

static void vin_conv_enqueue_free(mm_vin_data *p_vin_data, int d,
				  struct vin_frame_node *node)
{
	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_add_tail(&node->list, &p_vin_data->dev[d].conv.free_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
}

static void vin_conv_enqueue_processed(mm_vin_data *p_vin_data, int d,
				       struct vin_frame_node *node)
{
	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_add_tail(&node->list,
			  &p_vin_data->dev[d].conv.processed_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
}

/* Dequeue a node from conv.processed_list and enqueue it to free_list */
static void vin_conv_processed_to_free(mm_vin_data *p_vin_data, int d,
				       struct vin_frame_node *node)
{
	pthread_mutex_lock(&p_vin_data->frame_lock);
	mpp_list_del(&node->list);
	mpp_list_add_tail(&node->list, &p_vin_data->dev[d].conv.free_list);
	pthread_mutex_unlock(&p_vin_data->frame_lock);
}

static void mm_vin_do_osd(mm_vin_data *p_vin_data, struct vin_frame_node *node)
{
	int i = node->frame.dev_id;
	char text[128] = { 0 };
	struct tm local_tm;

	if (!p_vin_data->dev[i].osd)
		return;

	mpp_get_local_tm(&local_tm);
	snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d",
		 1900 + local_tm.tm_year, 1 + local_tm.tm_mon, local_tm.tm_mday,
		 local_tm.tm_hour, local_tm.tm_min, local_tm.tm_sec);

	aic_osd_update_text(p_vin_data->dev[i].osd, AIC_OSD_ID_TIME, text);

	p_vin_data->perf[i].tm_start = mm_get_time_us();
	if (mpp_frame_sync(&node->frame.mpp_frame, CACHE_INVALID) < 0)
		logw("vin%d: invalidate osd frame cache failed", i);
	aic_osd_draw(p_vin_data->dev[i].osd, node->frame.vaddr[0],
		     node->frame.vaddr[1],
		     node->frame.mpp_frame.buf.stride[0],
		     node->frame.mpp_frame.buf.stride[1]);

	if (mpp_frame_sync(&node->frame.mpp_frame, CACHE_FLUSH) < 0)
		logw("vin%d: sync osd frame cache failed", i);
	p_vin_data->perf[i].tm_end = mm_get_time_us();

	mm_vin_show_perf(p_vin_data, i);
	p_vin_data->frame_info[i].osd_ok_num++;
}

static int vin_send_to_venc(mm_vin_data *p_vin_data,
			    struct vin_frame_node *node)
{
	int id = node->frame.dev_id;
	mm_component *p_venc_comp;
	mm_buffer mbuf = {0};
	s32 ret;

	if (node->is_conv)
		vin_conv_enqueue_processed(p_vin_data, id, node);
	else
		vin_enqueue_processed(p_vin_data, node);

	memcpy(&mbuf.frame, &node->frame, sizeof(struct mm_frame));
	mbuf.size = sizeof(struct mm_frame);
	mbuf.type = MM_BUFFER_DATA_FRAME;

	p_venc_comp = p_vin_data->out_port_bind.p_bind_comp;
	if (p_vin_data->out_port_bind.flag && p_venc_comp)
		ret = mm_send_buffer(p_venc_comp, &mbuf);
	else
		ret = -1;
	if (ret) {
		p_vin_data->frame_info[id].send_fail_num++;
		if (node->is_conv) {
			/* Converted frame: back to the converted-frame pool */
			vin_conv_processed_to_free(p_vin_data, id, node);
			return 0;
		}

		/* move back from processed to empty */
		pthread_mutex_lock(&p_vin_data->frame_lock);
		struct vin_frame_node *iter, *tmp;
		mpp_list_for_each_entry_safe(iter, tmp,
					     &p_vin_data->dev[id].processed_list, list) {
			if (iter == node) {
				mpp_list_del(&iter->list);
				mpp_list_add_tail(&iter->list,
						  &p_vin_data->dev[id].empty_list);
				break;
			}
		}
		pthread_mutex_unlock(&p_vin_data->frame_lock);
		if (!p_vin_data->p_callback ||
		    !p_vin_data->p_callback->giveback_buffer) {
			loge("p_callback is null.");
			return -1;
		}
		/* giveback frame to user to queue buf */
		p_vin_data->p_callback->giveback_buffer(
			p_vin_data->h_self, p_vin_data->p_app_data, &mbuf);
		return -1;
	}
	p_vin_data->frame_info[id].send_ok_num++;
	return 0;
}

/* send_buffer: called from recorder thread.
 * Share source DVP frame, enqueued to
 * ready_list for OSD processing in the vin thread.
 */
static s32 mm_vin_send_buffer(mm_handle h_component, mm_buffer *buffer)
{
	mm_vin_data *p_vin_data;
	struct mm_frame *src_frame;
	struct vin_frame_node *node;
	int dev_id;

	if (!h_component || !buffer || !buffer->data)
		return -1;

	p_vin_data =
		(mm_vin_data *)(((mm_component *)h_component)->p_comp_private);

	src_frame = (struct mm_frame *)&buffer->frame;
	dev_id = src_frame->dev_id;
	if (dev_id < 0 || dev_id >= p_vin_data->dev_num) {
		loge("invalid dev_id %d, max %d", dev_id, p_vin_data->dev_num);
		return -1;
	}

	node = vin_dequeue_empty(p_vin_data, dev_id);
	if (!node) {
		logw("dev %d: no empty frame node, drop frame", dev_id);
		p_vin_data->frame_info[dev_id].recv_fail_num++;
		return -1;
	}
	p_vin_data->frame_info[dev_id].recv_ok_num++;

	memcpy(&node->frame, src_frame, sizeof(struct mm_frame));

	/* enqueue local buffer for OSD processing in vin thread */
	vin_enqueue_ready(p_vin_data, node);
	return 0;
}

s32 mm_vin_component_deinit(mm_handle h_component)
{
	struct aic_message msg = {0};
	mm_vin_data *p_vin_data;
	mm_component *p_comp;
	s32 error = MM_ERROR_NONE;
	int id;

	p_comp = (mm_component *)h_component;
	p_vin_data = (mm_vin_data *)p_comp->p_comp_private;

	pthread_mutex_lock(&p_vin_data->state_lock);
	if (p_vin_data->state != MM_STATE_LOADED) {
		logd("component is in %d, not in LOADED", p_vin_data->state);
		pthread_mutex_unlock(&p_vin_data->state_lock);
		return MM_ERROR_INVALID_STATE;
	}
	pthread_mutex_unlock(&p_vin_data->state_lock);

	msg.message_id = MM_COMMAND_STOP;
	msg.data_size = 0;
	aic_msg_put(&p_vin_data->msg, &msg);
	mpp_thread_delete(p_vin_data->thread_handle);

	pthread_mutex_destroy(&p_vin_data->state_lock);
	aic_msg_destroy(&p_vin_data->msg);
	pthread_mutex_destroy(&p_vin_data->frame_lock);

	for (id = 0; id < p_vin_data->dev_num; id++) {
		if (p_vin_data->dev[id].osd) {
			aic_osd_destroy(p_vin_data->dev[id].osd);
			p_vin_data->dev[id].osd = NULL;
		}
		vin_conv_deinit(&p_vin_data->dev[id].conv);
	}

	mpp_free(p_vin_data);
	logd("mm_vin_component_deinit");
	return error;
}

s32 mm_vin_component_init(mm_handle h_component)
{
	mm_component *p_comp;
	mm_vin_data *p_vin_data;
	s32 error = MM_ERROR_NONE;
	s8 state_lock_init = 0;
	s8 frame_lock_init = 0;
	s8 msg_create = 0;
	int i, d;

	logd("mm_vin_component_init....");

	p_comp = (mm_component *)h_component;

	p_vin_data = (mm_vin_data *)mpp_alloc(sizeof(mm_vin_data));
	if (!p_vin_data) {
		loge("mpp_alloc(mm_vin_data) fail!");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	memset(p_vin_data, 0, sizeof(mm_vin_data));
	p_comp->p_comp_private = (void *)p_vin_data;
	p_vin_data->state = MM_STATE_LOADED;
	p_vin_data->h_self = p_comp;
	p_vin_data->dev_num = 1; /* default 1, updated via set_config */

	p_comp->set_callback = mm_vin_set_callback;
	p_comp->send_command = mm_vin_set_command;
	p_comp->get_state = mm_vin_process_state;
	p_comp->get_parameter = mm_vin_get_parameter;
	p_comp->set_parameter = mm_vin_set_parameter;
	p_comp->get_config = mm_vin_get_config;
	p_comp->set_config = mm_vin_set_config;
	p_comp->bind_request = mm_vin_bind_request;
	p_comp->deinit = mm_vin_component_deinit;
	p_comp->send_buffer = mm_vin_send_buffer;
	p_comp->giveback_buffer = mm_vin_giveback_buffer;

	p_vin_data->out_port_def.port_index = VIN_PORT_OUT_INDEX;
	p_vin_data->out_port_def.enable = MM_TRUE;
	p_vin_data->out_port_def.dir = MM_DIR_OUTPUT;

	if (aic_msg_create(&p_vin_data->msg) < 0) {
		loge("aic_msg_create fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	msg_create = 1;

	if (pthread_mutex_init(&p_vin_data->state_lock, NULL)) {
		loge("state_lock init fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	state_lock_init = 1;

	if (pthread_mutex_init(&p_vin_data->frame_lock, NULL)) {
		loge("frame_lock init fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	frame_lock_init = 1;

	/* init lists for all possible devices */
	for (d = 0; d < VIN_DEV_NUM_MAX; d++) {
		struct vin_dev *dev = &p_vin_data->dev[d];

		mpp_list_init(&dev->empty_list);
		mpp_list_init(&dev->ready_list);
		mpp_list_init(&dev->processed_list);
		for (i = 0; i < VIN_FRAME_NODE_NUM; i++) {
			mpp_list_init(&dev->frame_nodes[i].list);
			mpp_list_add_tail(&dev->frame_nodes[i].list,
					  &dev->empty_list);
		}
	}

	p_vin_data->thread_handle = mpp_thread_create("vin", 0, 0,
		mm_vin_component_thread, p_vin_data);
	if (!p_vin_data->thread_handle) {
		loge("mpp_thread_create vin fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	return error;

_EXIT:

	if (p_vin_data) {
		if (state_lock_init)
			pthread_mutex_destroy(&p_vin_data->state_lock);
		if (frame_lock_init)
			pthread_mutex_destroy(&p_vin_data->frame_lock);
		if (msg_create)
			aic_msg_destroy(&p_vin_data->msg);
		mpp_free(p_vin_data);
		p_vin_data = NULL;
	}
	p_comp->p_comp_private = NULL;
	return error;
}

static void mm_vin_event_notify(mm_vin_data *p_vin_data, MM_EVENT_TYPE event,
				u32 data1, u32 data2, void *p_event_data)
{
	if (p_vin_data && p_vin_data->p_callback &&
	    p_vin_data->p_callback->event_handler) {
		p_vin_data->p_callback->event_handler(p_vin_data->h_self,
						      p_vin_data->p_app_data,
						      event, data1, data2,
						      p_event_data);
	}
}

static void mm_vin_state_change_to_idle(mm_vin_data *p_vin_data)
{
	if (MM_STATE_EXECUTING != p_vin_data->state &&
	    MM_STATE_LOADED != p_vin_data->state) {
		mm_vin_event_notify(p_vin_data, MM_EVENT_ERROR,
				    MM_ERROR_INCORRECT_STATE_TRANSITION,
				    p_vin_data->state, NULL);
		return;
	}
	p_vin_data->state = MM_STATE_IDLE;
	mm_vin_event_notify(p_vin_data, MM_EVENT_CMD_COMPLETE,
			    MM_COMMAND_STATE_SET, p_vin_data->state, NULL);
}

static void mm_vin_state_change_to_loaded(mm_vin_data *p_vin_data)
{
	if (MM_STATE_IDLE != p_vin_data->state) {
		mm_vin_event_notify(p_vin_data, MM_EVENT_ERROR,
				    MM_ERROR_INCORRECT_STATE_TRANSITION,
				    p_vin_data->state, NULL);
		return;
	}
	p_vin_data->state = MM_STATE_LOADED;
	mm_vin_event_notify(p_vin_data, MM_EVENT_CMD_COMPLETE,
			    MM_COMMAND_STATE_SET, p_vin_data->state, NULL);
}

static void mm_vin_state_change_to_executing(mm_vin_data *p_vin_data)
{
	mm_video_port_def *video_def;
	int d;

	if (MM_STATE_IDLE != p_vin_data->state) {
		mm_vin_event_notify(p_vin_data, MM_EVENT_ERROR,
				    MM_ERROR_INCORRECT_STATE_TRANSITION,
				    p_vin_data->state, NULL);
		loge("vin in wrong state %d", p_vin_data->state);
		return;
	}

	video_def = &p_vin_data->out_port_def.format.video;
	if (video_def->frame_width <= 0 || video_def->frame_height <= 0) {
		loge("wrong video params: w %d, h %d", video_def->frame_width,
		     video_def->frame_height);
		goto failed;
	}

	for (d = 0; d < p_vin_data->dev_num; d++) {
		struct vin_dev *dev = &p_vin_data->dev[d];

		dev->frame_w = video_def->frame_width;
		dev->frame_h = video_def->frame_height;

		if (vin_conv_init(&dev->conv, video_def->pixel_format,
				 dev->frame_w, dev->frame_h) < 0) {
			loge("dev %d: init NV16 -> NV12 converter failed", d);
			goto failed;
		}

		/* create OSD per device */
		dev->osd = aic_osd_create(dev->frame_w, dev->frame_h);
		if (!dev->osd) {
			loge("dev %d: create osd failed", d);
			goto failed;
		}
		aic_osd_set_region(dev->osd, AIC_OSD_ID_TIME, 0, 0, NULL);
		aic_osd_enable_region(dev->osd, AIC_OSD_ID_TIME, 1);
	}

	p_vin_data->state = MM_STATE_EXECUTING;
	return;

failed:
	for (d = 0; d < p_vin_data->dev_num; d++) {
		if (p_vin_data->dev[d].osd) {
			aic_osd_destroy(p_vin_data->dev[d].osd);
			p_vin_data->dev[d].osd = NULL;
		}
		vin_conv_deinit(&p_vin_data->dev[d].conv);
	}
	mm_vin_event_notify(p_vin_data, MM_EVENT_ERROR,
			    MM_ERROR_INCORRECT_STATE_TRANSITION,
			    p_vin_data->state, NULL);
}

static int mm_vin_component_process_cmd(mm_vin_data *p_vin_data)
{
	s32 cmd = MM_COMMAND_UNKNOWN;
	struct aic_message message;
	s32 cmd_data = 0;

	if (aic_msg_get(&p_vin_data->msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_vin_data->state_lock);
			if (p_vin_data->state == (MM_STATE_TYPE)(cmd_data)) {
				mm_vin_event_notify(p_vin_data, MM_EVENT_ERROR,
						    MM_ERROR_SAME_STATE, 0,
						    NULL);
				pthread_mutex_unlock(&p_vin_data->state_lock);
				goto CMD_EXIT;
			}
			switch ((MM_STATE_TYPE)(cmd_data)) {
			case MM_STATE_LOADED:
				mm_vin_state_change_to_loaded(p_vin_data);
				break;
			case MM_STATE_IDLE:
				mm_vin_state_change_to_idle(p_vin_data);
				break;
			case MM_STATE_EXECUTING:
				mm_vin_state_change_to_executing(p_vin_data);
				break;
			default:
				break;
			}
			pthread_mutex_unlock(&p_vin_data->state_lock);
		} else if (MM_COMMAND_STOP == cmd) {
			logi("mm_vin_component_thread ready to exit!!!");
			goto CMD_EXIT;
		}
	}

CMD_EXIT:
	return cmd;
}

static struct vin_frame_node *mm_vin_do_conv(mm_vin_data *p_vin_data, int id,
					     struct vin_frame_node *node)
{
	struct vin_conv *conv = &p_vin_data->dev[id].conv;
	struct vin_frame_node *pro_node;
	int ret;

	if (!vin_check_do_conv(conv, node))
		return node;

	pro_node = vin_conv_dequeue_free(p_vin_data, id);
	if (!pro_node) {
		logw("dev %d: no free conv node, drop", id);
		vin_giveback_ready_frame(p_vin_data, node);
		return NULL;
	}

	ret = vin_conv_process(conv, pro_node, &node->frame);

	/* Conversion is done, the capture frame can be returned now */
	vin_giveback_ready_frame(p_vin_data, node);

	if (ret < 0) {
		vin_conv_enqueue_free(p_vin_data, id, pro_node);
		return NULL;
	}

	return pro_node;
}

static void mm_vin_component_thread(void *p_thread_data)
{
	mm_vin_data *p_vin_data = (mm_vin_data *)p_thread_data;
	struct vin_frame_node *node, *pro_node;
	s32 cmd, i;

	while (1) {
		cmd = mm_vin_component_process_cmd(p_vin_data);
		if (MM_COMMAND_STATE_SET == cmd)
			continue;
		if (MM_COMMAND_STOP == cmd)
			break;

		if (p_vin_data->state != MM_STATE_EXECUTING) {
			aic_msg_wait_new_msg(&p_vin_data->msg, 5000);
			continue;
		}

		/* iterate all devices for ready frames */
		for (i = 0; i < p_vin_data->dev_num; i++) {
			node = vin_wait_dequeue_ready(p_vin_data, i);
			if (!node)
				continue;

			pro_node = mm_vin_do_conv(p_vin_data, i, node);
			if (!pro_node)
				continue;

			/* OSD overlay */
			mm_vin_do_osd(p_vin_data, pro_node);

			/* send to venc (node goes to its processed list) */
			vin_send_to_venc(p_vin_data, pro_node);
		}
		aic_msg_wait_new_msg(&p_vin_data->msg, 0);
	}
}
