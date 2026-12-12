/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: middle media vdec component
 */

#include "mm_vdec_component.h"

#include <inttypes.h>

#include <malloc.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "aic_message.h"
#include "mpp_dec_type.h"
#include "mpp_decoder.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_thread.h"

#define VDEC_INPORT_STREAM_END_FLAG 0x01
#define VDEC_OUTPORT_SEND_ALL_FRAME_FLAG 0x08 // consume all frame in readylist

#define VDEC_BITSTREAM_BUFFER_SIZE (2 * 1024 * 1024)

#define VDEC_WAIT_STATE_POLL_MS 5
#define VDEC_WAIT_STATE_TIMEOUT_MS 3000
#define VDEC_WAIT_PAUSE_TIMEOUT_MS 10000

typedef struct mm_vdec_perf_info {
	s64 tm_start;
	s64 tm_end;
	s64 tm_last;
	s64 tm_total;
	s64 tm_max;
	u32 total_cnt;
} mm_vdec_perf_info;

typedef struct mm_vdec_data {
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

	struct mpp_decoder *p_decoder;
	struct decode_config decoder_config;
	enum mpp_codec_type codec_type;
	s32 rotation_angle;
	MM_BOOL rotation_changed;
	s32 dynamic_rotate_flag;

	mpp_thread_t thread_handle;
	struct aic_message_queue s_msg;
	s32 flags;
	pthread_mutex_t dec_lock;
	pthread_mutex_t in_pkt_lock;
	pthread_mutex_t out_frame_lock;
	u32 decoder_total_num;
	u32 decoder_ok_num;
	u32 decoder_fail_num;
	MM_BOOL keep_last_frame_en;
	MM_BOOL wait_for_ready_pkt;
	MM_BOOL wait_for_empty_frame;
	MM_BOOL pkt_end_flag;
	MM_BOOL debug_en;
	mm_vdec_perf_info perf;
} mm_vdec_data;

static void mm_vdec_component_thread(void *p_thread_data);
static void mm_vdec_show_debug_info(mm_vdec_data *p_vdec_data);


static void mm_vdec_wait_state(mm_handle h_component, MM_STATE_TYPE des_state, s32 timeout_ms)
{
	MM_STATE_TYPE state;
	s32 left_times = timeout_ms / VDEC_WAIT_STATE_POLL_MS;

	while (1) {
		mm_get_state(h_component, &state);
		if (state == des_state)
			return;

		if (left_times-- <= 0) {
			loge("vdec comp wait state(%d) timeout(%d ms)", des_state, timeout_ms);
			return;
		}

		usleep(VDEC_WAIT_STATE_POLL_MS * 1000);
	}
}

static s32 mm_vdec_send_command(mm_handle h_component, MM_COMMAND_TYPE cmd, u32 param1, void *p_cmd_data)
{
	mm_vdec_data *p_vdec_data;
	s32 error = MM_ERROR_NONE;
	struct aic_message s_msg;
	int try_count = 0;
	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);
	memset(&s_msg, 0, sizeof(s_msg));
	s_msg.message_id = cmd;
	s_msg.param = param1;
	s_msg.data_size = 0;

	// now not use always NULL
	if (p_cmd_data != NULL)
		s_msg.data = p_cmd_data;

	if (MM_COMMAND_WKUP == (s32) cmd) {
		while (try_count < 3) {
			if (p_vdec_data->wait_for_empty_frame == MM_TRUE) {
				pthread_mutex_lock(&p_vdec_data->out_frame_lock);
				aic_msg_put(&p_vdec_data->s_msg, &s_msg);
				p_vdec_data->wait_for_empty_frame = MM_FALSE;
				pthread_mutex_unlock(&p_vdec_data->out_frame_lock);
				break;
			} else if (p_vdec_data->wait_for_ready_pkt == MM_TRUE) {
				pthread_mutex_lock(&p_vdec_data->in_pkt_lock);
				aic_msg_put(&p_vdec_data->s_msg, &s_msg);
				p_vdec_data->wait_for_ready_pkt = MM_FALSE;
				pthread_mutex_unlock(&p_vdec_data->in_pkt_lock);
				break;
			}
			usleep(3000);
			try_count++;
		}

	} else {
		if (MM_COMMAND_EOS == (s32) cmd) {
			p_vdec_data->pkt_end_flag = MM_TRUE;
		}
		aic_msg_put(&p_vdec_data->s_msg, &s_msg);
	}

	return error;
}

static s32 mm_vdec_get_port_def(mm_vdec_data *p_vdec_data, void *p_param)
{
	mm_param_port_def *port = (mm_param_port_def *) p_param;

	if (port->port_index == VDEC_PORT_IN_INDEX) {
		memcpy(port, &p_vdec_data->in_port_def, sizeof(mm_param_port_def));
	} else if (port->port_index == VDEC_PORT_OUT_INDEX) {
		memcpy(port, &p_vdec_data->out_port_def, sizeof(mm_param_port_def));
	} else {
		return MM_ERROR_BAD_PARAMETER;
	}

	return MM_ERROR_NONE;
}

static s32 mm_vdec_get_parameter(mm_handle h_component, MM_INDEX_TYPE index, void *p_param)
{
	mm_vdec_data *p_vdec_data;
	s32 error = MM_ERROR_NONE;

	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION:
		error = mm_vdec_get_port_def(p_vdec_data, p_param);
		break;

	case MM_INDEX_PARAM_VIDEO_DECODER_HANDLE:
		*((struct mpp_decoder **) p_param) = p_vdec_data->p_decoder;
		break;
	default:
		error = MM_ERROR_UNSUPPORT;
		break;
	}

	return error;
}

static s32 mm_vdec_check_type(enum mpp_codec_type vcodec_type)
{
	if (vcodec_type == MPP_CODEC_VIDEO_DECODER_MJPEG || vcodec_type == MPP_CODEC_VIDEO_DECODER_H264)
		return 0;
#ifdef MPEG12_DECODER
	if (vcodec_type == MPP_CODEC_VIDEO_DECODER_MPEG12)
		return 0;
#endif
#ifdef MPEG4_DECODER
	if (vcodec_type == MPP_CODEC_VIDEO_DECODER_MPEG4 || vcodec_type == MPP_CODEC_VIDEO_DECODER_MPEG4_311)
		return 0;
#endif
	loge("Not support video decoder: %s.\n", mm_vcodec_get_str(vcodec_type));
	return MM_ERROR_UNSUPPORT;
}

static s32 mm_vdec_create_decoder(mm_vdec_data *p_vdec_data)
{
	s32 ret = MM_ERROR_NONE;
	struct mpp_decoder *dec = NULL;

	if (!p_vdec_data) {
		loge("Uninit vdec component.\n");
		return MM_ERROR_UNSUPPORT;
	}

	dec = mpp_decoder_create(p_vdec_data->codec_type);
	if (dec == NULL) {
		loge("mpp_decoder_create %s fail.\n",
			mm_vcodec_get_str(p_vdec_data->codec_type));
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	ret = mpp_decoder_init(dec, &p_vdec_data->decoder_config);
	if (ret) {
		loge("mpp_decoder_init %s failed with %d",
			mm_vcodec_get_str(p_vdec_data->codec_type), ret);
		ret = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto exit;
	}

	if (p_vdec_data->codec_type != MPP_CODEC_VIDEO_DECODER_MJPEG) {
		ret = mpp_decoder_control(dec, MPP_DEC_INIT_CMD_SET_PRE_ALLOC_ROT_BUF,
					  &p_vdec_data->dynamic_rotate_flag);
		if (ret) {
			loge("mpp_decoder_control %s set pre alloc rotbuf failed with %d",
				mm_vcodec_get_str(p_vdec_data->codec_type), ret);
		}
	}

	p_vdec_data->p_decoder = dec;

	return MM_ERROR_NONE;
exit:
	if (dec)
		mpp_decoder_destory(dec);
	return ret;
}

static s32 mm_vdec_recreate_decoder(mm_handle h_component)
{
	mm_component *h_vrender_comp = NULL;
	mm_vdec_data *p_vdec_data;
	mm_param_u32 param = {0};
	s32 ready_packet_num = 0;
	s32 render_frame_num = 0;
	s32 ret = MM_ERROR_NONE;
	s32 try_times = 0;

	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);

	if (!p_vdec_data || !p_vdec_data->p_decoder)
		return MM_ERROR_NULL_POINTER;

	h_vrender_comp = p_vdec_data->out_port_bind.p_bind_comp;
	if (!h_vrender_comp)
		return MM_ERROR_NULL_POINTER;

	// 1. wait for decoder decode all packet
	do {
		ret = mpp_decoder_control(p_vdec_data->p_decoder, MPP_DEC_GET_READY_PACKET_NUMBER, &ready_packet_num);
		if (ret != 0) {
			loge("get vdecoder ready_packet_num failed\n");
			return MM_ERROR_UNSUPPORT;
		}
		if (ready_packet_num > 0) {
			mm_vdec_send_command(h_component, MM_COMMAND_WKUP, 0, NULL);
			usleep(10000);
		}
		ret = mpp_decoder_control(p_vdec_data->p_decoder, MPP_DEC_GET_RENDER_FRAME_NUMBER, &render_frame_num);
		if (ret != 0) {
			loge("get vdecoder render_frame_num failed\n");
			return MM_ERROR_UNSUPPORT;
		}
		if (render_frame_num > 0) {
			mm_send_command(h_vrender_comp, MM_COMMAND_WKUP, 0, NULL);
			usleep(10000);
		}
	} while ((ready_packet_num > 0 || render_frame_num > 0) && (try_times++ < 100));

	if ((ready_packet_num > 0 || render_frame_num > 0) && (try_times >= 100)) {
		loge("wait consume decoder packet(%d) and frame(%d) timeout(%d)",
			ready_packet_num, render_frame_num, try_times);
	}

	// 2. set vdecoder and vrender pause state
	mm_send_command(h_component, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
	mm_vdec_wait_state(h_component, MM_STATE_PAUSE, VDEC_WAIT_STATE_TIMEOUT_MS);

	mm_send_command(h_vrender_comp, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
	mm_vdec_wait_state(h_vrender_comp, MM_STATE_PAUSE, VDEC_WAIT_STATE_TIMEOUT_MS);
	mm_set_config(h_vrender_comp, MM_INDEX_CONFIG_GIVEBACK_ALL_FRAME, NULL);

	param.u32 = 1;
	mm_set_parameter(h_vrender_comp, MM_INDEX_VENDOR_VIDEO_RENDER_KEEP_LAST_FRAME, &param);
	mm_set_config(h_vrender_comp, MM_INDEX_VENDOR_VIDEO_RENDER_DEINIT, NULL);
	mm_set_config(h_vrender_comp, MM_INDEX_VENDOR_VIDEO_RENDER_INIT, NULL);
	p_vdec_data->keep_last_frame_en = MM_TRUE;

	printf("source stream changed, and recreate decoder\n");

	// 3. recreate decoder
	pthread_mutex_lock(&p_vdec_data->dec_lock);
	mpp_decoder_reset(p_vdec_data->p_decoder);
	if (p_vdec_data->p_decoder) {
		mpp_decoder_destory(p_vdec_data->p_decoder);
		p_vdec_data->p_decoder = NULL;
	}

	ret = mm_vdec_create_decoder(p_vdec_data);
	if (ret) {
		loge("mm_vdec_create_decoder failed with %d",  ret);
		ret = MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	// 4. set vrender run state
	pthread_mutex_unlock(&p_vdec_data->dec_lock);
	mm_send_command(h_component, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
	mm_send_command(h_vrender_comp, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
	mm_vdec_send_command(h_component, MM_COMMAND_WKUP, 0, NULL);
	mm_send_command(h_vrender_comp, MM_COMMAND_WKUP, 0, NULL);

	logd("mm_vdec_recreate_decoder ret %d\n", ret);
	return ret;
}

static s32 mm_vdec_release_last_frame(mm_vdec_data *p_vdec_data)
{
	mm_component *h_vrender_comp = NULL;
	mm_param_u32 param = {0};
	s32 ret = MM_ERROR_NONE;

	if (!p_vdec_data || !p_vdec_data->p_decoder)
		return MM_ERROR_NULL_POINTER;

	h_vrender_comp = p_vdec_data->out_port_bind.p_bind_comp;
	if (!h_vrender_comp)
		return MM_ERROR_NULL_POINTER;

	ret = mm_get_parameter(h_vrender_comp, MM_INDEX_PARAM_VIDEO_RENDER_NUM_GET, &param);
	if (ret || param.u32 == 0) {
		logw("no frame (%d) to release failed %d.\n", param.u32, ret);
		return MM_ERROR_EMPTY_DATA;
	}

	param.u32 = 0;
	ret = mm_set_parameter(h_vrender_comp, MM_INDEX_VENDOR_VIDEO_RENDER_KEEP_LAST_FRAME, &param);
	if (ret) {
		loge("set release last frame failed %d.", ret);
		return MM_ERROR_UNDEFINED;
	}

	return MM_ERROR_NONE;
}

static s32 mm_vdec_set_port_format(mm_vdec_data *p_vdec_data, mm_video_param_port_format *port_format)
{
	if (port_format->port_index == VDEC_PORT_IN_INDEX) {
		p_vdec_data->in_port_def.format.video.codec_type = port_format->codec_type;
		p_vdec_data->in_port_def.format.video.pixel_format = port_format->pixel_format;
		if (mm_vdec_check_type(port_format->codec_type))
			return MM_ERROR_UNSUPPORT;

		p_vdec_data->codec_type = port_format->codec_type;
		p_vdec_data->decoder_config.pix_fmt = port_format->pixel_format;
		p_vdec_data->decoder_config.bitstream_buffer_size = VDEC_BITSTREAM_BUFFER_SIZE;
		p_vdec_data->decoder_config.extra_frame_num = 1;
		p_vdec_data->decoder_config.packet_count = 10;
	} else if (port_format->port_index == VDEC_PORT_OUT_INDEX) {
		logw("now no need to set out port param\n");
		return MM_ERROR_UNSUPPORT;
	} else {
		loge("MM_ERROR_BAD_PARAMETER\n");
	}

	return MM_ERROR_NONE;
}

static s32 mm_vdec_set_parameter(mm_handle h_component, MM_INDEX_TYPE index, void *p_param)
{
	mm_vdec_data *p_vdec_data;
	s32 error = MM_ERROR_NONE;
	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);
	switch (index) {
	case MM_INDEX_PARAM_VIDEO_PORT_FORMAT:
		error = mm_vdec_set_port_format(p_vdec_data, (mm_video_param_port_format *) p_param);
		break;

	case MM_INDEX_PARAM_VIDEO_STREAM_START_FLAG:
		mm_vdec_recreate_decoder(h_component);
		break;

	case MM_INDEX_PARAM_VIDEO_STREAM_END_FLAG:
		pthread_mutex_lock(&p_vdec_data->in_pkt_lock);
		p_vdec_data->flags |= VDEC_INPORT_STREAM_END_FLAG;
		pthread_mutex_unlock(&p_vdec_data->in_pkt_lock);
		break;

	case MM_INDEX_PARAM_PRINT_DEBUG_INFO:
		p_vdec_data->debug_en = ((mm_param_u32 *) p_param)->u32;
		mm_vdec_show_debug_info(p_vdec_data);
		break;

	default:
		break;
	}

	return error;
}

static s32 mm_vdec_get_state(mm_handle h_component, MM_STATE_TYPE *p_state)
{
	mm_vdec_data *p_vdec_data;
	s32 error = MM_ERROR_NONE;
	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);

	pthread_mutex_lock(&p_vdec_data->state_lock);
	*p_state = p_vdec_data->state;
	pthread_mutex_unlock(&p_vdec_data->state_lock);

	return error;
}

static s32 mm_vdec_wait_pause(mm_handle h_component, s32 timeout_ms)
{
	mm_vdec_data *p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);
	mm_handle h_vender_comp = p_vdec_data->out_port_bind.p_bind_comp;
	s32 left_times = timeout_ms / VDEC_WAIT_STATE_POLL_MS;
	MM_STATE_TYPE vendor_state = MM_STATE_INVALID;
	MM_STATE_TYPE state = MM_STATE_INVALID;

	if (!h_vender_comp) {
		loge("vrender component is not bind\n");
		return MM_ERROR_NULL_POINTER;
	}

	while (1) {
		mm_vdec_get_state(h_component, &state);
		mm_get_state(h_vender_comp, &vendor_state);
		if (MM_STATE_PAUSE == state && MM_STATE_PAUSE == vendor_state)
			return MM_ERROR_NONE;

		if (left_times-- <= 0) {
			loge("wait vdec & vrender pause timeout(%d ms)\n", timeout_ms);
			return MM_ERROR_INVALID_STATE;
		}

		usleep(VDEC_WAIT_STATE_POLL_MS * 1000);
	}

	return MM_ERROR_NONE;
}

static s32 mm_vdec_get_config(mm_handle h_component, MM_INDEX_TYPE index, void *p_config)
{
	s32 error = MM_ERROR_NONE;

	return error;
}

static s32 mm_vdec_set_config(mm_handle h_component, MM_INDEX_TYPE index, void *p_config)
{
	s32 error = MM_ERROR_NONE;
	mm_vdec_data *p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_CONFIG_TIME_POSITION:
		// 1 wait video Render & Vdec enter pause state
		error = mm_vdec_wait_pause(h_component, VDEC_WAIT_PAUSE_TIMEOUT_MS);
		if (error != MM_ERROR_NONE) {
			break;
		}

		// 2 clear flag
		p_vdec_data->flags = 0;

		// 3 clear decoder buff
		printf("mpp_decoder_reset\n");
		mpp_decoder_reset(p_vdec_data->p_decoder);

		break;

    case MM_INDEX_CONFIG_COMMON_ROTATE:
		if (!p_config) {
			loge("vdec config rotate is null\n");
			return MM_ERROR_BAD_PARAMETER;
		}
		if (p_vdec_data->rotation_angle != ((mm_config_rotation *)p_config)->rotation) {
			pthread_mutex_lock(&p_vdec_data->dec_lock);
			p_vdec_data->rotation_angle = ((mm_config_rotation *)p_config)->rotation;
			p_vdec_data->rotation_changed = MM_TRUE;
			pthread_mutex_unlock(&p_vdec_data->dec_lock);
		}
		break;
	case MM_INDEX_CONFIG_DYNAMIC_ROTATE_FLAG:
		p_vdec_data->dynamic_rotate_flag = *(s32 *)p_config;
		break;

	default:
		break;
	}
	return error;
}

static s32 mm_vdec_set_rotation(mm_vdec_data *p_vdec_data)
{
	s32 error = MM_ERROR_NONE;

	if (p_vdec_data == NULL || p_vdec_data->p_decoder == NULL) {
		loge("vdec or video decoder is null\n");
		return MM_ERROR_NULL_POINTER;
	}

	if (!p_vdec_data->rotation_changed)
		return MM_ERROR_NONE;

	pthread_mutex_lock(&p_vdec_data->dec_lock);
	error = mpp_decoder_control(p_vdec_data->p_decoder,
				    MPP_DEC_INIT_CMD_SET_ROT_FLIP_FLAG,
				    &p_vdec_data->rotation_angle);
	if (error != 0)
		loge("set vdecoder rotate failed %d\n", error);
	p_vdec_data->rotation_changed = MM_FALSE;
	pthread_mutex_unlock(&p_vdec_data->dec_lock);

	return error;
}

static s32 mm_vdec_bind_request(mm_handle h_comp, u32 port, mm_handle h_bind_comp, u32 bind_port)
{
	s32 error = MM_ERROR_NONE;
	mm_param_port_def *p_port;
	mm_bind_info *p_bind_info;
	mm_vdec_data *p_vdec_data;
	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_comp)->p_comp_private);
	if (p_vdec_data->state != MM_STATE_LOADED) {
		loge("Component is not in MM_STATE_LOADED,it is in%d,it can not tunnel\n", p_vdec_data->state);
		return MM_ERROR_INVALID_STATE;
	}
	if (port == VDEC_PORT_IN_INDEX) {
		p_port = &p_vdec_data->in_port_def;
		p_bind_info = &p_vdec_data->in_port_bind;
	} else if (port == VDEC_PORT_OUT_INDEX) {
		p_port = &p_vdec_data->out_port_def;
		p_bind_info = &p_vdec_data->out_port_bind;
	} else {
		loge("component can not find port :%u\n", port);
		return MM_ERROR_BAD_PARAMETER;
	}

	// cancle setup tunnel
	if (NULL == h_bind_comp && 0 == bind_port) {
		p_bind_info->flag = MM_FALSE;
		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		return MM_ERROR_NONE;
	}

	if (p_port->dir == MM_DIR_OUTPUT) {
		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		p_bind_info->flag = MM_TRUE;
	} else if (p_port->dir == MM_DIR_INPUT) {
		mm_param_port_def bind_port_param;
		bind_port_param.port_index = bind_port;
		mm_get_parameter(h_bind_comp, MM_INDEX_PARAM_PORT_DEFINITION, &bind_port_param);

		if (bind_port_param.dir != MM_DIR_OUTPUT) {
			loge("both ports are input.\n");
			return MM_ERROR_PORT_NOT_COMPATIBLE;
		}

		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		p_bind_info->flag = MM_TRUE;
	} else {
		loge("port is neither output nor input.\n");
		return MM_ERROR_PORT_NOT_COMPATIBLE;
	}
	return error;
}

static s32 mm_vdec_set_callback(mm_handle h_component, mm_callback *p_cb, void *p_app_data)
{
	s32 error = MM_ERROR_NONE;
	mm_vdec_data *p_vdec_data;
	p_vdec_data = (mm_vdec_data *) (((mm_component *) h_component)->p_comp_private);
	p_vdec_data->p_callback = p_cb;
	p_vdec_data->p_app_data = p_app_data;
	return error;
}

s32 mm_vdec_component_deinit(mm_handle h_component)
{
	struct aic_message s_msg = {0};
	s32 error = MM_ERROR_NONE;
	mm_component *p_comp;
	mm_vdec_data *p_vdec_data;

	p_comp = (mm_component *) h_component;

	p_vdec_data = (mm_vdec_data *) p_comp->p_comp_private;

	pthread_mutex_lock(&p_vdec_data->state_lock);
	if (p_vdec_data->state != MM_STATE_LOADED) {
		loge("compoent is in %d,but not in MM_STATE_LOADED(1),can not FreeHandle.\n", p_vdec_data->state);
		pthread_mutex_unlock(&p_vdec_data->state_lock);
		return MM_ERROR_UNSUPPORT;
	}
	pthread_mutex_unlock(&p_vdec_data->state_lock);

	s_msg.message_id = MM_COMMAND_STOP;
	s_msg.data_size = 0;
	aic_msg_put(&p_vdec_data->s_msg, &s_msg);
	mpp_thread_delete(p_vdec_data->thread_handle);

	pthread_mutex_destroy(&p_vdec_data->dec_lock);
	pthread_mutex_destroy(&p_vdec_data->in_pkt_lock);
	pthread_mutex_destroy(&p_vdec_data->out_frame_lock);
	pthread_mutex_destroy(&p_vdec_data->state_lock);

	aic_msg_destroy(&p_vdec_data->s_msg);

	if (p_vdec_data->p_decoder) {
		mpp_decoder_destory(p_vdec_data->p_decoder);
		p_vdec_data->p_decoder = NULL;
	}

	mpp_free(p_vdec_data);
	p_vdec_data = NULL;

	logd("mm_vdec_component_deinit\n");
	return error;
}

s32 mm_vdec_component_init(mm_handle h_component)
{
	mm_component *p_comp;
	mm_vdec_data *p_vdec_data;
	s32 error = MM_ERROR_NONE;

	s8 msg_creat = 0;
	s8 dec_lock_init = 0;
	s8 pkt_lock_init = 0;
	s8 frame_lock_init = 0;
	s8 state_lock_init = 0;

	p_comp = (mm_component *) h_component;

	p_vdec_data = (mm_vdec_data *) mpp_alloc(sizeof(mm_vdec_data));
	if (NULL == p_vdec_data) {
		loge("mpp_alloc(sizeof(mm_vdec_data) fail!");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	memset(p_vdec_data, 0x0, sizeof(mm_vdec_data));
	p_comp->p_comp_private = (void *) p_vdec_data;
	p_vdec_data->state = MM_STATE_LOADED;
	p_vdec_data->h_self = p_comp;

	p_comp->set_callback = mm_vdec_set_callback;
	p_comp->send_command = mm_vdec_send_command;
	p_comp->get_state = mm_vdec_get_state;
	p_comp->get_parameter = mm_vdec_get_parameter;
	p_comp->set_parameter = mm_vdec_set_parameter;
	p_comp->get_config = mm_vdec_get_config;
	p_comp->set_config = mm_vdec_set_config;
	p_comp->bind_request = mm_vdec_bind_request;
	p_comp->deinit = mm_vdec_component_deinit;

	p_vdec_data->port_param.ports = 2;
	p_vdec_data->port_param.start_port_num = 0x0;

	p_vdec_data->in_port_def.port_index = VDEC_PORT_IN_INDEX;
	p_vdec_data->in_port_def.enable = MM_TRUE;
	p_vdec_data->in_port_def.dir = MM_DIR_INPUT;

	p_vdec_data->out_port_def.port_index = VDEC_PORT_OUT_INDEX;
	p_vdec_data->out_port_def.enable = MM_TRUE;
	p_vdec_data->out_port_def.dir = MM_DIR_OUTPUT;

	p_vdec_data->in_port_bind.port_index = VDEC_PORT_IN_INDEX;
	p_vdec_data->in_port_bind.p_self_comp = h_component;
	p_vdec_data->out_port_bind.port_index = VDEC_PORT_OUT_INDEX;
	p_vdec_data->out_port_bind.p_self_comp = h_component;

	p_vdec_data->pkt_end_flag = MM_FALSE;
	p_vdec_data->perf.tm_start = p_vdec_data->perf.tm_last = mm_get_time_us();

	if (pthread_mutex_init(&p_vdec_data->dec_lock, NULL)) {
		loge("pthread_mutex_init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	dec_lock_init = 1;

	if (pthread_mutex_init(&p_vdec_data->in_pkt_lock, NULL)) {
		loge("pthread_mutex_init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	pkt_lock_init = 1;

	if (pthread_mutex_init(&p_vdec_data->out_frame_lock, NULL)) {
		loge("pthread_mutex_init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	frame_lock_init = 1;

	if (aic_msg_create(&p_vdec_data->s_msg) < 0) {
		loge("aic_msg_create fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	msg_creat = 1;

	if (pthread_mutex_init(&p_vdec_data->state_lock, NULL)) {
		loge("pthread_mutex_init fail!\n");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	state_lock_init = 1;

	// Create the component thread
	p_vdec_data->thread_handle = mpp_thread_create("vdec", 0, 0, mm_vdec_component_thread, p_vdec_data);
	if (!p_vdec_data->thread_handle) {
		loge("mpp_thread_create vdec fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}

	return error;

_EXIT:
	if (dec_lock_init)
		pthread_mutex_destroy(&p_vdec_data->dec_lock);
	if (frame_lock_init)
		pthread_mutex_destroy(&p_vdec_data->out_frame_lock);
	if (pkt_lock_init)
		pthread_mutex_destroy(&p_vdec_data->in_pkt_lock);
	if (state_lock_init)
		pthread_mutex_destroy(&p_vdec_data->state_lock);
	if (msg_creat)
		aic_msg_destroy(&p_vdec_data->s_msg);

	if (p_vdec_data) {
		mpp_free(p_vdec_data);
		p_comp->p_comp_private = p_vdec_data = NULL;
	}

	return error;
}

static void mm_vdec_event_notify(mm_vdec_data *p_vdec_data, MM_EVENT_TYPE event, u32 data1, u32 data2,
				 void *p_event_data)
{
	if (p_vdec_data && p_vdec_data->p_callback && p_vdec_data->p_callback->event_handler) {
		p_vdec_data->p_callback->event_handler(p_vdec_data->h_self, p_vdec_data->p_app_data, event, data1,
						       data2, p_event_data);
	}
}

static void mm_vdec_state_change_to_invalid(mm_vdec_data *p_vdec_data)
{
	p_vdec_data->state = MM_STATE_INVALID;
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INVALID_STATE, 0, NULL);
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_CMD_COMPLETE, MM_COMMAND_STATE_SET, p_vdec_data->state, NULL);
}

static void mm_vdec_state_change_to_idle(mm_vdec_data *p_vdec_data)
{
	int ret;
	if (p_vdec_data->state == MM_STATE_LOADED) {
		// create decoder
		if (p_vdec_data->p_decoder == NULL) {
			ret = mm_vdec_create_decoder(p_vdec_data);
			if (ret) {
				mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
						     p_vdec_data->state, NULL);
				return;
			}
		}
	} else if (p_vdec_data->state == MM_STATE_PAUSE) {
	} else if (p_vdec_data->state == MM_STATE_EXECUTING) {
	} else {
		mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_vdec_data->state, NULL);
		loge("MM_ERROR_INCORRECT_STATE_TRANSITION\n");
		return;
	}
	p_vdec_data->state = MM_STATE_IDLE;
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_CMD_COMPLETE, MM_COMMAND_STATE_SET, p_vdec_data->state, NULL);
}

static void mm_vdec_state_change_to_pause(mm_vdec_data *p_vdec_data)
{
	if (p_vdec_data->state == MM_STATE_LOADED) {
	} else if (p_vdec_data->state == MM_STATE_IDLE) {
	} else if (p_vdec_data->state == MM_STATE_EXECUTING) {
	} else {
		mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_vdec_data->state, NULL);
		loge("MM_ERROR_INCORRECT_STATE_TRANSITION\n");
		return;
	}
	p_vdec_data->state = MM_STATE_PAUSE;
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_CMD_COMPLETE, MM_COMMAND_STATE_SET, p_vdec_data->state, NULL);
}

static void mm_vdec_state_change_to_loaded(mm_vdec_data *p_vdec_data)
{
	if (p_vdec_data->state == MM_STATE_IDLE) {
	} else if (p_vdec_data->state == MM_STATE_EXECUTING) {
	} else if (p_vdec_data->state == MM_STATE_PAUSE) {
	} else {
		mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_vdec_data->state, NULL);
		loge("MM_ERROR_INCORRECT_STATE_TRANSITION\n");
		return;
	}
	p_vdec_data->state = MM_STATE_LOADED;
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_CMD_COMPLETE, MM_COMMAND_STATE_SET, p_vdec_data->state, NULL);
}

static void mm_vdec_state_change_to_executing(mm_vdec_data *p_vdec_data)
{
	if (p_vdec_data->state == MM_STATE_LOADED) {
		mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_vdec_data->state, NULL);
		loge("MM_ERROR_INCORRECT_STATE_TRANSITION\n");
		return;
	} else if (p_vdec_data->state == MM_STATE_IDLE) {
	} else if (p_vdec_data->state == MM_STATE_PAUSE) {
	} else {
		mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_vdec_data->state, NULL);
		loge("MM_ERROR_INCORRECT_STATE_TRANSITION\n");
		return;
	}
	p_vdec_data->state = MM_STATE_EXECUTING;
	mm_vdec_event_notify(p_vdec_data, MM_EVENT_CMD_COMPLETE, MM_COMMAND_STATE_SET, p_vdec_data->state, NULL);
}

static int mm_vdec_component_process_cmd(mm_vdec_data *p_vdec_data)
{
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 cmd_data;
	struct aic_message message;

	if (aic_msg_get(&p_vdec_data->s_msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		logi("cmd:%d, cmd_data:%d\n", cmd, cmd_data);
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_vdec_data->state_lock);
			if (p_vdec_data->state == (MM_STATE_TYPE)(cmd_data)) {
				mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_SAME_STATE, 0, NULL);
				pthread_mutex_unlock(&p_vdec_data->state_lock);
				goto CMD_EXIT;
			}
			switch (cmd_data) {
			case MM_STATE_INVALID:
				mm_vdec_state_change_to_invalid(p_vdec_data);
				break;
			case MM_STATE_LOADED:
				mm_vdec_state_change_to_loaded(p_vdec_data);
				break;
			case MM_STATE_IDLE:
				mm_vdec_state_change_to_idle(p_vdec_data);
				break;
			case MM_STATE_EXECUTING:
				mm_vdec_state_change_to_executing(p_vdec_data);
				break;
			case MM_STATE_PAUSE:
				mm_vdec_state_change_to_pause(p_vdec_data);
				break;
			default:
				break;
			}
			pthread_mutex_unlock(&p_vdec_data->state_lock);
		}
		if (MM_COMMAND_STOP == cmd) {
			logw("ready to exit!!!\n");
			goto CMD_EXIT;
		}
	}

CMD_EXIT:
	return cmd;
}

static void mm_vdec_show_debug_info(mm_vdec_data *p_vdec_data)
{
	if (!p_vdec_data->debug_en)
		return;

	printf("************************Video_decoder comp info***********************\n");
	printf("total    dec_ok    dec_fail\n");
	printf("%5u    %6u    %8u\n", p_vdec_data->decoder_total_num, p_vdec_data->decoder_ok_num,
	       p_vdec_data->decoder_fail_num);
	printf("\nstate: %s\n", mm_component_sta_to_str(p_vdec_data->state));
}

static void mm_vdec_show_perf(mm_vdec_data *p_vdec_data)
{
	s64 tm_cal_period, tm_cur_dec;
	if (!p_vdec_data->debug_en)
		return;

	tm_cur_dec = p_vdec_data->perf.tm_end - p_vdec_data->perf.tm_start;
	tm_cal_period = p_vdec_data->perf.tm_start - p_vdec_data->perf.tm_last;
	p_vdec_data->perf.tm_max = tm_cur_dec > p_vdec_data->perf.tm_max ?
		tm_cur_dec : p_vdec_data->perf.tm_max;
	p_vdec_data->perf.tm_total += tm_cur_dec;
	p_vdec_data->perf.total_cnt++;
	if (tm_cal_period >= MM_MEDIA_PERF_PERIOD_TIME) {
		printf("video decoder perf info:\n");
		printf("\tAvgDecTm(ms)    FPS    Count    Period(ms)    MaxDecTm(ms)\n");
		printf("\t%12ld    %3ld    %5u    %10ld    %11ld\n\n",
		       p_vdec_data->perf.tm_total / (p_vdec_data->perf.total_cnt * 1000),
		       p_vdec_data->perf.total_cnt * 1000000 / tm_cal_period,
		       p_vdec_data->perf.total_cnt, tm_cal_period / 1000,
		       p_vdec_data->perf.tm_max / 1000);

		p_vdec_data->perf.total_cnt = 0;
		p_vdec_data->perf.tm_total = 0;
        p_vdec_data->perf.tm_last = p_vdec_data->perf.tm_start;
	}
}

static void mm_vdec_special_process(mm_vdec_data *p_vdec_data)
{
	if (p_vdec_data->keep_last_frame_en) {
		if (mm_vdec_release_last_frame(p_vdec_data) == MM_ERROR_NONE) {
			logi("mm_vdec_release_last_frame success.\n");
			p_vdec_data->keep_last_frame_en = MM_FALSE;
		}
	}
}

static void mm_vdec_component_thread(void *p_thread_data)
{
	mm_vdec_data *p_vdec_data = (mm_vdec_data *) p_thread_data;
	mm_bind_info *p_bind_video_render;
	MM_BOOL b_notify_frame_end = 0;
	mm_bind_info *p_bind_demuxer;
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 dec_ret = 0;

	p_bind_demuxer = &p_vdec_data->in_port_bind;
	p_bind_video_render = &p_vdec_data->out_port_bind;

	while (1) {
	_AIC_MSG_GET_:

		/* process cmd and change state*/
		cmd = mm_vdec_component_process_cmd(p_vdec_data);
		if (MM_COMMAND_STATE_SET == cmd) {
			continue;
		} else if (MM_COMMAND_STOP == cmd) {
			goto _EXIT;
		}

		if (p_vdec_data->state != MM_STATE_EXECUTING) {
			// usleep(1000);
			aic_msg_wait_new_msg(&p_vdec_data->s_msg, 0);
			continue;
		}

		if (p_vdec_data->flags & VDEC_OUTPORT_SEND_ALL_FRAME_FLAG) {
			if (!b_notify_frame_end) {
				// notify app decoder end
				mm_vdec_event_notify(p_vdec_data, MM_EVENT_BUFFER_FLAG, 0, 0, NULL);

				b_notify_frame_end = 1;
			}
			aic_msg_wait_new_msg(&p_vdec_data->s_msg, 0);
			continue;
		}
		b_notify_frame_end = 0;

		mm_vdec_set_rotation(p_vdec_data);
		/* do video decode*/
		p_vdec_data->decoder_total_num++;
		p_vdec_data->perf.tm_start = mm_get_time_us();
		pthread_mutex_lock(&p_vdec_data->dec_lock);
		dec_ret = mpp_decoder_decode(p_vdec_data->p_decoder);
		pthread_mutex_unlock(&p_vdec_data->dec_lock);
		if (dec_ret == DEC_OK) {
			logd("mpp_decoder_decode ok!!!\n");
			p_vdec_data->perf.tm_end = mm_get_time_us();
			mm_send_command(p_bind_video_render->p_bind_comp, MM_COMMAND_WKUP, 0, NULL);
			p_vdec_data->decoder_ok_num++;
			mm_vdec_show_perf(p_vdec_data);
		} else if (dec_ret == DEC_NO_READY_PACKET) {
			pthread_mutex_lock(&p_vdec_data->in_pkt_lock);
			p_vdec_data->wait_for_ready_pkt = MM_TRUE;
			pthread_mutex_unlock(&p_vdec_data->in_pkt_lock);
			mm_send_command(p_bind_demuxer->p_bind_comp, MM_COMMAND_WKUP, 0, NULL);

			if (p_vdec_data->pkt_end_flag) {
				mm_send_command(p_bind_video_render->p_bind_comp, MM_COMMAND_EOS, 0, NULL);
				p_vdec_data->pkt_end_flag = 0;
			}
			p_vdec_data->decoder_fail_num++;
		} else if (dec_ret == DEC_NO_EMPTY_FRAME) {
			pthread_mutex_lock(&p_vdec_data->out_frame_lock);
			p_vdec_data->wait_for_empty_frame = MM_TRUE;
			pthread_mutex_unlock(&p_vdec_data->out_frame_lock);
			mm_send_command(p_bind_video_render->p_bind_comp, MM_COMMAND_WKUP, 0, NULL);
			p_vdec_data->decoder_fail_num++;
		} else if (dec_ret == DEC_NO_RENDER_FRAME) {
			loge("mpp_decoder_decode ret:%d !!!\n", dec_ret);
			p_vdec_data->decoder_fail_num++;
		} else {
			// ASSERT();
			loge("mpp_decoder_decode error serious,do not keep decoding ret:%d\n", dec_ret);
			mm_vdec_event_notify(p_vdec_data, MM_EVENT_ERROR, MM_ERROR_MB_ERRORS_IN_FRAME, 0, NULL);
			p_vdec_data->flags |= VDEC_OUTPORT_SEND_ALL_FRAME_FLAG;
			p_vdec_data->decoder_fail_num++;
			goto _AIC_MSG_GET_;
		}

		/* wait cmd wkup*/
		if (dec_ret == DEC_NO_READY_PACKET) {
			pthread_mutex_lock(&p_vdec_data->in_pkt_lock);
			if (!(p_vdec_data->flags & VDEC_INPORT_STREAM_END_FLAG)) {
				pthread_mutex_unlock(&p_vdec_data->in_pkt_lock);
				aic_msg_wait_new_msg(&p_vdec_data->s_msg, 0);
			} else {
				pthread_mutex_unlock(&p_vdec_data->in_pkt_lock);
				aic_msg_wait_new_msg(&p_vdec_data->s_msg, 5 * 1000);
			}
		} else if (dec_ret == DEC_NO_EMPTY_FRAME) {
			if (!(p_vdec_data->flags & VDEC_OUTPORT_SEND_ALL_FRAME_FLAG)) {
				aic_msg_wait_new_msg(&p_vdec_data->s_msg, 0);
			}
		}

		mm_vdec_special_process(p_vdec_data);
	}
_EXIT:
	mm_vdec_show_debug_info(p_vdec_data);
	return;
}
