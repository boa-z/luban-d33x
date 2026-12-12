/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: middle media venc component
 */

#include "mm_venc_component.h"
#include <malloc.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>
#include <sys/prctl.h>

#include "aic_message.h"
#include "aic_muxer.h"
#include "mpp_encoder.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_thread.h"

typedef struct mm_venc_frame_info {
	u32 receive_ok_num;
	u32 receive_fail_num;
	u32 giveback_ok_num;
	u32 giveback_fail_num;
	u32 encode_ok_num;
	u32 encode_fail_num;
} mm_venc_frame_info;

typedef struct mm_venc_perf_info {
	s64 tm_start;
	s64 tm_end;
	s64 tm_last;
	s64 tm_total;
	s64 tm_max;
	u32 total_cnt;
} mm_venc_perf_info;

typedef struct mm_venc_encoder {
	struct mpp_encoder *encoder;
	void   *priv_data;
	s32    dev_id;
	s32    chn_id;
} mm_venc_encoder;

typedef struct mm_venc_snapshot {
	struct mpp_encoder *encoder;
	struct mpp_packet packet;
	MM_BOOL en;
	MM_BOOL ready;
} mm_venc_snapshot;

typedef struct mm_venc_data {
	MM_STATE_TYPE state;
	pthread_mutex_t state_lock;
	mm_callback *p_callback;
	void *p_app_data;
	mm_handle h_self;
	mm_port_param port_param;

	mm_param_port_def in_port_def;
	mm_param_port_def out_port_def;

	mm_bind_info in_port_bind;
	mm_bind_info out_port_bind;

	mpp_thread_t thread_handle;
	struct aic_message_queue msg;

	struct aic_av_video_stream video_stream;
	struct mm_venc_encoder vencoder[VENC_MAX_STRREAM_CHNS_NUM];
	struct mm_venc_snapshot snapshot[VENC_MAX_STRREAM_CHNS_NUM];
	pthread_mutex_t snap_lock;
	int chn_num;
	int dev_num;
	enum mpp_codec_type code_type;
	int quality; // 0- 100
	mm_venc_frame_info frame_info[VENC_MAX_STRREAM_CHNS_NUM];
	mm_venc_perf_info  perf[VENC_MAX_STRREAM_CHNS_NUM];
	MM_BOOL debug_en;
} mm_venc_data;

static void mm_venc_component_thread(void *p_thread_data);
static void mm_venc_show_debug_info(mm_venc_data *p_venc_data);


static s32 mm_venc_snapshot_create(mm_venc_data *p_venc_data, int chn_id)
{
	struct encode_config cfg = {0};
	struct mm_venc_snapshot *snap;

	if (chn_id < 0 || chn_id >= p_venc_data->chn_num)
		return -1;
	snap = &p_venc_data->snapshot[chn_id];

	cfg.packet_buffer_size =
		p_venc_data->video_stream.width *
		p_venc_data->video_stream.height * 4 / 5;

	/* Shoud be optimize after encoder delete the 1MB buf check. */
	if (cfg.packet_buffer_size < 1024 * 1024)
		cfg.packet_buffer_size = 1024 * 1024;
	snap->encoder = mpp_encoder_create(MPP_CODEC_VIDEO_ENCODER_MJPEG);
	if (!snap->encoder) {
		loge("chn %d: create snapshot encoder failed", chn_id);
		return -1;
	}
	if (mpp_encoder_init(snap->encoder, &cfg) < 0) {
		loge("chn %d: init snapshot encoder failed", chn_id);
		mpp_encoder_destory(snap->encoder);
		snap->encoder = NULL;
		return -1;
	}
	return 0;
}


static void mm_venc_snapshot_destroy(mm_venc_data *p_venc_data, int chn_id)
{
	struct mm_venc_snapshot *snap;

	if (chn_id < 0 || chn_id >= p_venc_data->chn_num)
		return;
	snap = &p_venc_data->snapshot[chn_id];
	if (snap->encoder)
		mpp_encoder_destory(snap->encoder);
	snap->encoder = NULL;
	snap->en = MM_FALSE;
	snap->ready = MM_FALSE;
}

static void mm_venc_snapshot_encode(mm_venc_data *p_venc_data, int chn_id,
				    struct mpp_frame *frame)
{
	int quality = p_venc_data->quality > 0 ? p_venc_data->quality : 80;
	struct mm_venc_snapshot *snap = &p_venc_data->snapshot[chn_id];
	int ret;

	if (!snap->encoder) {
		ret = mm_venc_snapshot_create(p_venc_data, chn_id);
		if (ret < 0) {
			loge("chn %d: create snapshot encoder failed", chn_id);
			return;
		}
	}

	mpp_encoder_set_parameter(snap->encoder, ENC_CMD_JPEG_QUALITY, &quality);
	ret = mpp_encoder_put_frame(snap->encoder, frame);
	if (ret < 0) {
		loge("chn %d: snapshot put frame failed %d", chn_id, ret);
		goto failed;
	}
	ret = mpp_encoder_encode(snap->encoder);
	if (ret != ENC_OK) {
		loge("chn %d: snapshot encode failed %d", chn_id, ret);
		goto failed;
	}
	/* Leave the packet in the encoder; muxer takes it via get_buffer. */
	snap->ready = MM_TRUE;
	return;

failed:
	mm_venc_snapshot_destroy(p_venc_data, chn_id);
}

static void mm_venc_set_snapshot(mm_venc_data *p_venc_data)
{
	int i;

	if (p_venc_data->video_stream.codec_type ==
		MPP_CODEC_VIDEO_ENCODER_MJPEG)
		return;

	pthread_mutex_lock(&p_venc_data->snap_lock);
	for (i = 0; i < p_venc_data->chn_num; i++)
		if (!p_venc_data->snapshot[i].ready)
			p_venc_data->snapshot[i].en = MM_TRUE;
	pthread_mutex_unlock(&p_venc_data->snap_lock);
}

static s32 set_encoder_params(mm_venc_data *p_venc_data, void *params)
{
	struct aic_av_video_stream *video_stream;
	mm_video_port_def *video_port;

	if (!p_venc_data || !params) {
		loge("venc data or params is null.");
		return MM_ERROR_NULL_POINTER;
	}
	video_port = &((mm_param_port_def *)params)->format.video;
	video_stream = &p_venc_data->video_stream;
	video_stream->width = video_port->frame_width;
	video_stream->height = video_port->frame_height;
	video_stream->codec_type = video_port->codec_type;
	video_stream->bit_rate = video_port->bitrate;
	video_stream->frame_rate = video_port->framerate;
	video_stream->max_ref_frames = 1;

	return MM_ERROR_NONE;
}

static s32 mm_venc_send_command(mm_handle h_component, MM_COMMAND_TYPE cmd,
				u32 param1, void *p_cmd_data)
{
	struct aic_message msg = {0};
	mm_venc_data *p_venc_data;
	s32 error = MM_ERROR_NONE;
	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);
	msg.message_id = cmd;
	msg.param = param1;
	msg.data_size = 0;

	aic_msg_put(&p_venc_data->msg, &msg);
	return error;
}

static s32 mm_venc_get_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				 void *p_param)
{
	mm_venc_data *p_venc_data;
	s32 error = MM_ERROR_NONE;

	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == VENC_PORT_IN_INDEX) {
			memcpy(port, &p_venc_data->in_port_def,
			       sizeof(mm_param_port_def));
		} else if (port->port_index == VENC_PORT_OUT_INDEX) {
			memcpy(port, &p_venc_data->out_port_def,
			       sizeof(mm_param_port_def));
		} else {
			error = MM_ERROR_BAD_PARAMETER;
		}
		break;
	}

	case MM_INDEX_PARAM_VIDEO_ENCODER_HANDLE: {
		mm_param_handle *handle = (mm_param_handle *)p_param;
		if (handle->id < 0 || handle->id >= p_venc_data->chn_num) {
			error = MM_ERROR_BAD_PARAMETER;
			handle->handle = NULL;
			break;
		}
		handle->handle = p_venc_data->vencoder[handle->id].encoder;
		break;
	}

	default:
		error = MM_ERROR_UNSUPPORT;
		break;
	}

	return error;
}

static s32 mm_venc_set_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				 void *p_param)
{
	mm_venc_data *p_venc_data;
	s32 error = MM_ERROR_NONE;

	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);
	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: { // width height
		error = set_encoder_params(p_venc_data, p_param);
		break;
	}
	case MM_INDEX_PARAM_QFACTOR: { // quality
		mm_image_param_qfactor *q = (mm_image_param_qfactor *)p_param;
		p_venc_data->quality = q->q_factor;
		break;
	}

	case MM_INDEX_PARAM_PRINT_DEBUG_INFO: {
		p_venc_data->debug_en = ((mm_param_u32 *)p_param)->u32;
		mm_venc_show_debug_info(p_venc_data);
		break;
	}

	case MM_INDEX_PARAM_DEV_NUM: {
		p_venc_data->dev_num = ((mm_param_u32 *)p_param)->u32;
		p_venc_data->chn_num = p_venc_data->dev_num * VENC_STRREAM_CHN_NUM;
		break;
	}

	case MM_INDEX_VENDOR_VIDEO_ENC_CAPTURE: {
		mm_venc_set_snapshot(p_venc_data);
		break;
	}

	default:
		break;
	}
	return error;
}

static s32 mm_venc_get_config(mm_handle h_component, MM_INDEX_TYPE nIndex,
			      void *p_config)
{
	s32 error = MM_ERROR_NONE;
	return error;
}

static s32 mm_venc_set_config(mm_handle h_component, MM_INDEX_TYPE nIndex,
			      void *p_config)
{
	s32 error = MM_ERROR_NONE;
	return error;
}

static s32 mm_venc_get_state(mm_handle h_component, MM_STATE_TYPE *p_state)
{
	s32 error = MM_ERROR_NONE;
	mm_venc_data *p_venc_data;
	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);

	pthread_mutex_lock(&p_venc_data->state_lock);
	*p_state = p_venc_data->state;
	pthread_mutex_unlock(&p_venc_data->state_lock);

	return error;
}

static s32 mm_venc_bind_request(mm_handle h_comp, u32 port,
				mm_handle h_bind_comp, u32 bind_port)
{
	s32 error = MM_ERROR_NONE;
	mm_param_port_def *p_port;
	mm_bind_info *p_bind_info;
	mm_venc_data *p_venc_data;
	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_comp)->p_comp_private);
	if (p_venc_data->state != MM_STATE_LOADED) {
		loge("Component is not in MM_STATE_LOADED,it is in%d,it can not tunnel\n",
		     p_venc_data->state);
		return MM_ERROR_INVALID_STATE;
	}
	if (port == VENC_PORT_IN_INDEX) {
		p_port = &p_venc_data->in_port_def;
		p_bind_info = &p_venc_data->in_port_bind;
	} else if (port == VENC_PORT_OUT_INDEX) {
		p_port = &p_venc_data->out_port_def;
		p_bind_info = &p_venc_data->out_port_bind;
	} else {
		loge("component can not find port :%d\n", port);
		return MM_ERROR_BAD_PARAMETER;
	}

	// cancel setup tunnel
	if (NULL == h_bind_comp && 0 == bind_port) {
		p_bind_info->flag = MM_FALSE;
		p_bind_info->port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		return MM_ERROR_NONE;
	}

	if (p_port->dir == MM_DIR_OUTPUT) {
		p_bind_info->port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		p_bind_info->flag = MM_TRUE;
	} else if (p_port->dir == MM_DIR_INPUT) {
		mm_param_port_def port_def;
		port_def.port_index = bind_port;
		mm_get_parameter(h_bind_comp, MM_INDEX_PARAM_PORT_DEFINITION,
				 &port_def);
		if (port_def.dir != MM_DIR_OUTPUT) {
			loge("both ports are input.\n");
			return MM_ERROR_PORT_NOT_COMPATIBLE;
		}
		p_bind_info->port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		p_bind_info->flag = MM_TRUE;
	} else {
		loge("port is neither output nor input.\n");
		return MM_ERROR_PORT_NOT_COMPATIBLE;
	}
	return error;
}

static s32 mm_venc_send_buffer(mm_handle h_component, mm_buffer *buffer)
{
	struct aic_message msg = {0};
	s32 error = MM_ERROR_NONE;
	mm_venc_data *p_venc_data;
	struct mpp_frame frame;
	s32 chn_id = -1;
	s32 i;

	if (!h_component || !(((mm_component *)h_component)->p_comp_private))
		return -1;

	if (!buffer)
		return -1;

	if (buffer->type != MM_BUFFER_DATA_FRAME ||
	    buffer->size != sizeof(struct mm_frame)) {
		loge("buf type: %d, size: %d", buffer->type, buffer->size);
		return -1;
	}

	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);

	for (i = 0; i < p_venc_data->chn_num; i++) {
		if (buffer->frame.dev_id == p_venc_data->vencoder[i].dev_id) {
			chn_id = p_venc_data->vencoder[i].chn_id;
			break;
		}
	}
	if (chn_id < 0 || chn_id >= p_venc_data->chn_num ||
		!p_venc_data->vencoder[chn_id].encoder) {
		loge("invalid chn_id %d, chn_num %d",
			chn_id, p_venc_data->chn_num);
		return -1;
	}
	memcpy(&frame, &buffer->frame.mpp_frame, sizeof(struct mpp_frame));
	logd("frame: id %d, pts: %lld, chn_id:%d.", frame.id, frame.pts, chn_id);

	pthread_mutex_lock(&p_venc_data->snap_lock);
	if (p_venc_data->snapshot[chn_id].en &&
	    !p_venc_data->snapshot[chn_id].ready) {
		mm_venc_snapshot_encode(p_venc_data, chn_id, &frame);
		p_venc_data->snapshot[chn_id].en = MM_FALSE;
	}
	pthread_mutex_unlock(&p_venc_data->snap_lock);

	error = mpp_encoder_put_frame(p_venc_data->vencoder[chn_id].encoder, &frame);
	if (error < 0) {
		logd("Failed to put frame to encoder");
		p_venc_data->frame_info[chn_id].receive_fail_num++;
		return -1;
	}

	p_venc_data->frame_info[chn_id].receive_ok_num++;
	msg.message_id = MM_COMMAND_NOPS;
	msg.data_size = 0;
	aic_msg_put(&p_venc_data->msg, &msg);
	return 0;
}

static s32 mm_venc_get_buffer(mm_handle h_component, mm_buffer *buffer)
{
	mm_venc_data *p_venc_data;
	struct mpp_packet *packet;
	s32 chn_id;
	s32 ret;

	if (!h_component || !(((mm_component *)h_component)->p_comp_private))
		return -1;

	if (!buffer)
		return -1;

	if (buffer->type != MM_BUFFER_DATA_PACKET ||
	    buffer->size != sizeof(struct mm_packet)) {
		loge("buf type: %d, size: %d", buffer->type, buffer->size);
		return -1;
	}

	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);
	chn_id = buffer->packet.dev_id;
	if (chn_id < 0 || chn_id >= p_venc_data->chn_num)
		return -1;

	packet = &buffer->packet.mpp_packet;
	if (buffer->packet.stream_type == MM_STREAM_TYPE_JPEG) {
		struct mm_venc_snapshot *snap = &p_venc_data->snapshot[chn_id];

		pthread_mutex_lock(&p_venc_data->snap_lock);
		if (!snap->encoder || !snap->ready) {
			pthread_mutex_unlock(&p_venc_data->snap_lock);
			return MM_ERROR_EMPTY_DATA;
		}
		ret = mpp_encoder_get_packet(snap->encoder, packet);
		if (ret == ENC_OK)
			snap->ready = MM_FALSE;
		pthread_mutex_unlock(&p_venc_data->snap_lock);
		return ret;
	}

	if (!p_venc_data->vencoder[chn_id].encoder)
		return -1;
	return mpp_encoder_get_packet(p_venc_data->vencoder[chn_id].encoder,
				      packet);
}

static s32 mm_venc_giveback_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
	mm_venc_data *p_venc_data;
	struct mpp_packet *packet;
	s32 chn_id;
	s32 ret;

	if (!h_component || !(((mm_component *)h_component)->p_comp_private))
		return -1;

	if (!p_buffer)
		return -1;

	if (p_buffer->type != MM_BUFFER_DATA_PACKET ||
	    p_buffer->size != sizeof(struct mm_packet)) {
		loge("buf type: %d, size: %d", p_buffer->type, p_buffer->size);
		return -1;
	}

	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);
	chn_id = p_buffer->packet.dev_id;
	if (chn_id < 0 || chn_id >= p_venc_data->chn_num)
		return -1;

	packet = &p_buffer->packet.mpp_packet;
	if (p_buffer->packet.stream_type == MM_STREAM_TYPE_JPEG) {
		struct mm_venc_snapshot *snap = &p_venc_data->snapshot[chn_id];

		pthread_mutex_lock(&p_venc_data->snap_lock);
		ret = snap->encoder ?
		      mpp_encoder_put_packet(snap->encoder, packet) : -1;
		/* one-shot encoder: free it together with its packet */
		mm_venc_snapshot_destroy(p_venc_data, chn_id);
		pthread_mutex_unlock(&p_venc_data->snap_lock);
		return ret;
	}

	if (!p_venc_data->vencoder[chn_id].encoder)
		return -1;
	return mpp_encoder_put_packet(p_venc_data->vencoder[chn_id].encoder,
				      packet);
}

static s32 mm_venc_set_callback(mm_handle h_component, mm_callback *p_callback,
				void *p_app_data)
{
	s32 error = MM_ERROR_NONE;
	mm_venc_data *p_venc_data;
	p_venc_data =
		(mm_venc_data *)(((mm_component *)h_component)->p_comp_private);
	p_venc_data->p_callback = p_callback;
	p_venc_data->p_app_data = p_app_data;
	return error;
}

static void release_frame_callback(struct mpp_frame *frame, void *user_data)
{
	mm_venc_encoder *p_vencoder = (mm_venc_encoder *)user_data;
	mm_venc_data *p_venc_data;
	mm_component *p_vin_comp;
	s32 ret = MM_ERROR_NONE;
	mm_buffer mbuf;

	if (!frame || !user_data) {
		loge("frame or user_data is null.");
		return;
	}
	if (!p_vencoder->priv_data) {
		loge("vencoder private data is null.");
		return;
	}
	p_venc_data = (mm_venc_data *)p_vencoder->priv_data;

	memcpy(&mbuf.frame.mpp_frame, frame, sizeof(struct mpp_frame));
	mbuf.size = sizeof(struct mm_frame);
	mbuf.type = MM_BUFFER_DATA_FRAME;
	mbuf.frame.dev_id = p_vencoder->dev_id;
	mbuf.frame.chn_id = p_vencoder->chn_id;

	/* if bound to a vin component, return buffer directly to it */
	p_vin_comp = p_venc_data->in_port_bind.p_bind_comp;
	if (p_venc_data->in_port_bind.flag && p_vin_comp) {
		ret = mm_giveback_buffer(p_vin_comp, &mbuf);
	} else if (p_venc_data->p_callback &&
		   p_venc_data->p_callback->giveback_buffer) {
		ret = p_venc_data->p_callback->giveback_buffer(
			p_venc_data->h_self, p_venc_data->p_app_data, &mbuf);
	} else {
		loge("no giveback path for frame");
		return;
	}
	if (ret) {
		p_venc_data->frame_info[p_vencoder->chn_id].giveback_fail_num++;
		loge("release frame callback failed %d, pts: %lld, id:%u", ret,
		     frame->pts, frame->id);
		return;
	}
	p_venc_data->frame_info[p_vencoder->chn_id].giveback_ok_num++;

	logd("release frame callback, pts: %lld, id:%u", frame->pts, frame->id);
}

static s32 mm_venc_create_encoder(mm_venc_data *p_venc_data)
{
	struct aic_av_video_stream *video_stream;
	struct encode_config enc_cfg = { 0 };
	struct mm_venc_encoder *p_vencoder;
	int i;


	if (!p_venc_data) {
		loge("p_venc_data is null.");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	video_stream = &p_venc_data->video_stream;
	for (i = 0; i < p_venc_data->chn_num; i++) {
		p_vencoder = &p_venc_data->vencoder[i];
		p_vencoder->chn_id = i;
		p_vencoder->dev_id = i % p_venc_data->dev_num;
		p_vencoder->priv_data = p_venc_data;
		p_vencoder->encoder = mpp_encoder_create(video_stream->codec_type);
		if (!p_vencoder->encoder) {
			loge("dev %d: create encoder failed", i);
			goto err;
		}
		logd("dev %d: init encoder", i);
		enc_cfg.packet_buffer_size = 2 * 1024 * 1024;
		if (mpp_encoder_init(p_vencoder->encoder, &enc_cfg) < 0) {
			loge("dev %d: init encoder failed", i);
			mpp_encoder_destory(p_vencoder->encoder);
			p_vencoder->encoder = NULL;
			goto err;
		}

		mpp_encoder_set_callback(p_vencoder->encoder,
					 release_frame_callback, p_vencoder);
		if (video_stream->codec_type == MPP_CODEC_VIDEO_ENCODER_H264) {
			struct mpp_enc_h264_rc_mode rc_mode = {0};
			rc_mode.rc_mode = MPP_ENC_RC_MODE_VBR;
			rc_mode.target_bps = video_stream->bit_rate;
			rc_mode.max_bps = video_stream->bit_rate * 1.2;
			rc_mode.min_bps = video_stream->bit_rate * 0.8;
			rc_mode.min_mb_qp = 1;
			rc_mode.max_mb_qp = 50;
			rc_mode.gop = video_stream->frame_rate * 2;
			rc_mode.frame_rate = video_stream->frame_rate;
			mpp_encoder_set_parameter(p_vencoder->encoder,
				ENC_CMD_H264_RC_MODE, &rc_mode);
		}

		if (video_stream->codec_type == MPP_CODEC_VIDEO_ENCODER_MJPEG) {
			mpp_encoder_set_parameter(p_vencoder->encoder,
				ENC_CMD_JPEG_QUALITY, &p_venc_data->quality);
		}
	}

	return MM_ERROR_NONE;

err:
	for (i = 0; i < p_venc_data->chn_num; i++) {
		if (p_venc_data->vencoder[i].encoder) {
			mpp_encoder_destory(p_venc_data->vencoder[i].encoder);
			p_venc_data->vencoder[i].encoder = NULL;
		}
	}
	return MM_ERROR_INSUFFICIENT_RESOURCES;
}

static void mm_venc_destroy_encoder(mm_venc_data *p_venc_data)
{
	if (!p_venc_data)
		return;
	for (int i = 0; i < p_venc_data->chn_num; i++) {
		mm_venc_snapshot_destroy(p_venc_data, i);
		if (p_venc_data->vencoder[i].encoder) {
			mpp_encoder_destory(p_venc_data->vencoder[i].encoder);
			p_venc_data->vencoder[i].encoder = NULL;
		}
	}
}

static void mm_venc_show_debug_info(mm_venc_data *p_venc_data)
{
	int i = 0;
	if (!p_venc_data->debug_en)
		return;

	printf("**************************Venc comp info***************************\n");
	printf("\nFrame:  recv_ok    recv_fail    gb_ok    gb_fail\n");
	for (i = 0; i < p_venc_data->chn_num; i++) {
		printf("chn%2d: %7u    %9u    %5u    %7u\n", i,
		       p_venc_data->frame_info[i].receive_ok_num,
		       p_venc_data->frame_info[i].receive_fail_num,
		       p_venc_data->frame_info[i].giveback_ok_num,
		       p_venc_data->frame_info[i].giveback_fail_num);
	}

	printf("\nEncode:  enc_ok    enc_fail\n");
	for (i = 0; i < p_venc_data->chn_num; i++) {
		printf("chn%2d: %6u    %8u\n", i,
		       p_venc_data->frame_info[i].encode_ok_num,
		       p_venc_data->frame_info[i].encode_fail_num);
	}
	printf("\nstate: %s\n", mm_component_sta_to_str(p_venc_data->state));
	printf("\n");
}

static void mm_venc_show_perf(mm_venc_data *p_venc_data, int chn_id)
{
	s64 tm_cal_period, tm_cur_enc;
	mm_venc_perf_info *perf;
	if (!p_venc_data->debug_en || chn_id >= VENC_MAX_STRREAM_CHNS_NUM)
		return;

	perf = &p_venc_data->perf[chn_id];
	tm_cur_enc = perf->tm_end - perf->tm_start;
	tm_cal_period = perf->tm_start - perf->tm_last;
	perf->tm_max = tm_cur_enc > perf->tm_max ? tm_cur_enc : perf->tm_max;
	perf->tm_total += tm_cur_enc;
	perf->total_cnt++;
	if (tm_cal_period >= MM_MEDIA_PERF_PERIOD_TIME) {
		printf("video encoder[%d] perf info:\n", chn_id);
		printf("\tAvgEncTm(ms)    FPS    Count    Period(ms)    MaxEncTm(ms)\n");
		printf("\t%12ld    %3ld    %5u    %10ld    %11ld\n\n",
		       perf->tm_total / (perf->total_cnt * 1000),
		       perf->total_cnt * 1000000 / tm_cal_period,
		       perf->total_cnt, tm_cal_period / 1000,
		       perf->tm_max / 1000);

		perf->total_cnt = 0;
		perf->tm_total = 0;
		perf->tm_last = perf->tm_start;
	}
}

s32 mm_venc_component_deinit(mm_handle h_component)
{
	struct aic_message msg = {0};
	mm_venc_data *p_venc_data;
	s32 error = MM_ERROR_NONE;
	mm_component *p_comp;

	p_comp = (mm_component *)h_component;
	p_venc_data = (mm_venc_data *)p_comp->p_comp_private;

	pthread_mutex_lock(&p_venc_data->state_lock);
	if (p_venc_data->state != MM_STATE_LOADED) {
		logw("compoent is in %d,but not in MM_STATE_LOADED(1),can not FreeHandle.\n",
		     p_venc_data->state);
		pthread_mutex_unlock(&p_venc_data->state_lock);
		return MM_ERROR_INVALID_STATE;
	}
	pthread_mutex_unlock(&p_venc_data->state_lock);

	msg.message_id = MM_COMMAND_STOP;
	msg.data_size = 0;
	aic_msg_put(&p_venc_data->msg, &msg);
	mpp_thread_delete(p_venc_data->thread_handle);

	mm_venc_destroy_encoder(p_venc_data);

	pthread_mutex_destroy(&p_venc_data->state_lock);
	pthread_mutex_destroy(&p_venc_data->snap_lock);

	aic_msg_destroy(&p_venc_data->msg);

	mpp_free(p_venc_data);
	p_venc_data = NULL;
	return error;
}

s32 mm_venc_component_init(mm_handle h_component)
{
	mm_component *p_comp;
	mm_venc_data *p_venc_data;
	s32 error = MM_ERROR_NONE;
	s8 msg_create = 0;
	s8 state_lock_init = 0;
	s8 snap_lock_init = 0;

	p_comp = (mm_component *)h_component;

	p_venc_data = (mm_venc_data *)mpp_alloc(sizeof(mm_venc_data));

	if (NULL == p_venc_data) {
		loge("mpp_alloc(sizeof(mm_venc_data) fail!");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	memset(p_venc_data, 0x0, sizeof(mm_venc_data));
	p_comp->p_comp_private = (void *)p_venc_data;
	p_venc_data->state = MM_STATE_LOADED;
	p_venc_data->h_self = p_comp;

	p_comp->set_callback = mm_venc_set_callback;
	p_comp->send_command = mm_venc_send_command;
	p_comp->get_state = mm_venc_get_state;
	p_comp->get_parameter = mm_venc_get_parameter;
	p_comp->set_parameter = mm_venc_set_parameter;
	p_comp->get_config = mm_venc_get_config;
	p_comp->set_config = mm_venc_set_config;
	p_comp->bind_request = mm_venc_bind_request;
	p_comp->deinit = mm_venc_component_deinit;
	p_comp->get_buffer = mm_venc_get_buffer;
	p_comp->giveback_buffer = mm_venc_giveback_buffer;
	p_comp->send_buffer = mm_venc_send_buffer;

	p_venc_data->in_port_def.port_index = VENC_PORT_IN_INDEX;
	p_venc_data->in_port_def.enable = MM_TRUE;
	p_venc_data->in_port_def.dir = MM_DIR_INPUT;

	p_venc_data->out_port_def.port_index = VENC_PORT_OUT_INDEX;
	p_venc_data->out_port_def.enable = MM_TRUE;
	p_venc_data->out_port_def.dir = MM_DIR_OUTPUT;

	p_venc_data->in_port_bind.port_index = VENC_PORT_IN_INDEX;
	p_venc_data->in_port_bind.p_self_comp = h_component;
	p_venc_data->out_port_bind.port_index = VENC_PORT_OUT_INDEX;
	p_venc_data->out_port_bind.p_self_comp = h_component;

	if (pthread_mutex_init(&p_venc_data->state_lock, NULL)) {
		loge("pthread_mutex_init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	state_lock_init = 1;

	if (pthread_mutex_init(&p_venc_data->snap_lock, NULL)) {
		loge("snapshot mutex init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	snap_lock_init = 1;

	if (aic_msg_create(&p_venc_data->msg) < 0) {
		loge("aic_msg_create fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	msg_create = 1;

	// Create the component thread
	p_venc_data->thread_handle = mpp_thread_create("venc", 0, 0,
		mm_venc_component_thread, p_venc_data);
	if (!p_venc_data->thread_handle) {
		loge("mpp_thread_create fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}

	return error;

_EXIT:
	if (state_lock_init) {
		pthread_mutex_destroy(&p_venc_data->state_lock);
	}
	if (snap_lock_init) {
		pthread_mutex_destroy(&p_venc_data->snap_lock);
	}
	if (msg_create) {
		aic_msg_destroy(&p_venc_data->msg);
	}

	if (p_venc_data) {
		mpp_free(p_venc_data);
		p_venc_data = NULL;
	}
	p_comp->p_comp_private = NULL;
	return error;
}

static void mm_venc_event_notify(mm_venc_data *p_venc_data, MM_EVENT_TYPE event,
				 u32 data1, u32 data2, void *p_event_data)
{
	if (p_venc_data && p_venc_data->p_callback &&
	    p_venc_data->p_callback->event_handler) {
		p_venc_data->p_callback->event_handler(p_venc_data->h_self,
						       p_venc_data->p_app_data,
						       event, data1, data2,
						       p_event_data);
	}
}

static void mm_venc_state_change_to_invalid(mm_venc_data *p_venc_data)
{
	p_venc_data->state = MM_STATE_INVALID;
	mm_venc_event_notify(p_venc_data, MM_EVENT_ERROR,
			     MM_ERROR_INVALID_STATE, 0, NULL);
	mm_venc_event_notify(p_venc_data, MM_EVENT_CMD_COMPLETE,
			     MM_COMMAND_STATE_SET, p_venc_data->state, NULL);
}

static void mm_venc_state_change_to_idle(mm_venc_data *p_venc_data)
{
	if (MM_STATE_LOADED != p_venc_data->state &&
		MM_STATE_EXECUTING != p_venc_data->state &&
		MM_STATE_PAUSE != p_venc_data->state) {
		loge("venc in wrong state %d.\n", p_venc_data->state);
		goto fail;
	}
	if (p_venc_data->state == MM_STATE_LOADED) {
		if (mm_venc_create_encoder(p_venc_data))
			goto fail;
	}

	p_venc_data->state = MM_STATE_IDLE;
	mm_venc_event_notify(p_venc_data, MM_EVENT_CMD_COMPLETE,
			     MM_COMMAND_STATE_SET, p_venc_data->state, NULL);
	return;

fail:
	mm_venc_event_notify(p_venc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_venc_data->state, NULL);
}

static void mm_venc_state_change_to_loaded(mm_venc_data *p_venc_data)
{
	if (MM_STATE_IDLE == p_venc_data->state) {
		logi("mm_venc_state_change_to_loaded\n");

		p_venc_data->state = MM_STATE_LOADED;
		mm_venc_event_notify(p_venc_data, MM_EVENT_CMD_COMPLETE,
				     MM_COMMAND_STATE_SET, p_venc_data->state,
				     NULL);
	} else {
		mm_venc_event_notify(p_venc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_venc_data->state, NULL);
		loge("venc in wrong state %d.\n", p_venc_data->state);
	}
}

static void mm_venc_state_change_to_executing(mm_venc_data *p_venc_data)
{
	if (MM_STATE_IDLE != p_venc_data->state &&
		MM_STATE_PAUSE != p_venc_data->state) {
		mm_venc_event_notify(p_venc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_venc_data->state, NULL);
		loge("venc in wrong state %d.\n", p_venc_data->state);
		return;
	}
	p_venc_data->state = MM_STATE_EXECUTING;
}

static void mm_venc_state_change_to_pause(mm_venc_data *p_venc_data)
{
	if (MM_STATE_EXECUTING != p_venc_data->state) {
		mm_venc_event_notify(p_venc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_venc_data->state, NULL);
		loge("venc in wrong state %d.\n", p_venc_data->state);
		return;
	}
	p_venc_data->state = MM_STATE_PAUSE;
}

static int mm_venc_component_process_cmd(mm_venc_data *p_venc_data)
{
	s32 cmd = MM_COMMAND_UNKNOWN;
	struct aic_message message;
	s32 cmd_data;

	if (aic_msg_get(&p_venc_data->msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		logi("cmd:%d, cmd_data:%d\n", cmd, cmd_data);
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_venc_data->state_lock);
			if (p_venc_data->state == (MM_STATE_TYPE)(cmd_data)) {
				mm_venc_event_notify(p_venc_data,
						     MM_EVENT_ERROR,
						     MM_ERROR_SAME_STATE, 0,
						     NULL);
				pthread_mutex_unlock(&p_venc_data->state_lock);
				goto CMD_EXIT;
			}
			switch ((MM_STATE_TYPE)(cmd_data)) {
			case MM_STATE_INVALID:
				mm_venc_state_change_to_invalid(p_venc_data);
				break;
			case MM_STATE_LOADED:
				mm_venc_state_change_to_loaded(p_venc_data);
				break;
			case MM_STATE_IDLE:
				mm_venc_state_change_to_idle(p_venc_data);
				break;
			case MM_STATE_EXECUTING:
				mm_venc_state_change_to_executing(p_venc_data);
				break;
			case MM_STATE_PAUSE:
				mm_venc_state_change_to_pause(p_venc_data);
				break;
			default:
				break;
			}
			pthread_mutex_unlock(&p_venc_data->state_lock);
		} else if (MM_COMMAND_STOP == cmd) {
			logi("mm_venc_component_thread ready to exit!!!\n");
			goto CMD_EXIT;
		}
	}

CMD_EXIT:
	return cmd;
}

static void mm_venc_component_thread(void *p_thread_data)
{
	mm_venc_data *p_venc_data = (mm_venc_data *)p_thread_data;
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 ret = MM_ERROR_NONE;
	s32 i;

	while (1) {
		cmd = mm_venc_component_process_cmd(p_venc_data);
		if (MM_COMMAND_STATE_SET == cmd) {
			continue;
		} else if (MM_COMMAND_STOP == cmd) {
			goto _EXIT;
		}

		if (p_venc_data->state != MM_STATE_EXECUTING) {
			aic_msg_wait_new_msg(&p_venc_data->msg, 0);
			continue;
		}

		/* do encode — iterate all dev encoders */
		ret = ENC_NO_READY_FRAME;
		for (i = 0; i < p_venc_data->chn_num; i++) {
			if (!p_venc_data->vencoder[i].encoder)
				continue;
			p_venc_data->perf[i].tm_start = mm_get_time_us();
			ret = mpp_encoder_encode(p_venc_data->vencoder[i].encoder);
			if (ret == ENC_OK) {
				p_venc_data->perf[i].tm_end = mm_get_time_us();
				p_venc_data->frame_info[i].encode_ok_num++;
				mm_send_command(p_venc_data->out_port_bind.p_bind_comp,
						MM_COMMAND_WKUP, i, NULL);
				mm_venc_show_perf(p_venc_data, i);
				aic_msg_wait_new_msg(&p_venc_data->msg, 10000);
			} else if (ret == ENC_NO_EMPTY_PACKET || ret == ENC_NO_READY_FRAME) {
				p_venc_data->frame_info[i].encode_fail_num++;
				mm_send_command(p_venc_data->out_port_bind.p_bind_comp,
						MM_COMMAND_WKUP, i, NULL);
				aic_msg_wait_new_msg(&p_venc_data->msg, 20000);
			} else {
				p_venc_data->frame_info[i].encode_fail_num++;
				aic_msg_wait_new_msg(&p_venc_data->msg, 0);
			}
		}
	}

_EXIT:
	return;
}
