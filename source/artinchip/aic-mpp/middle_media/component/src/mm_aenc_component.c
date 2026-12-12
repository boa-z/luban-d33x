/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: middle media aenc component
 */

#include "mm_aenc_component.h"
#include <malloc.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>

#include "aic_audio_encoder.h"
#include "audio_frame_manager.h"
#include "audio_packet_manager.h"
#include "aic_message.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"
#include "mpp_thread.h"

typedef struct mm_aenc_frame_info {
	u32 encode_ok_num;
	u32 encode_fail_num;
} mm_aenc_frame_info;

typedef struct mm_aenc_data {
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

	struct aic_audio_encoder *encoder[AENC_MAX_STREAM_CHNS_NUM];
	mm_aenc_frame_info frame_info[AENC_MAX_STREAM_CHNS_NUM];
	enum aic_audio_codec_type codec_type;
	struct aic_audio_encode_config enc_cfg;
	s32 dev_num;
	s32 chn_num;
	MM_BOOL debug_en;
} mm_aenc_data;

static void mm_aenc_component_thread(void *p_thread_data);
static void mm_aenc_show_debug_info(mm_aenc_data *p_aenc_data);

static s32 mm_aenc_send_command(mm_handle h_component, MM_COMMAND_TYPE cmd,
				u32 param1, void *p_cmd_data)
{
	mm_aenc_data *p_aenc_data;
	struct aic_message msg;
	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_component)->p_comp_private);
	msg.message_id = cmd;
	msg.param = param1;
	msg.data_size = 0;

	aic_msg_put(&p_aenc_data->msg, &msg);
	return MM_ERROR_NONE;
}

static s32 mm_aenc_get_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				 void *p_param)
{
	mm_aenc_data *p_aenc_data;
	s32 error = MM_ERROR_NONE;

	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == AENC_PORT_IN_INDEX)
			memcpy(port, &p_aenc_data->in_port_def,
			       sizeof(mm_param_port_def));
		else if (port->port_index == AENC_PORT_OUT_INDEX)
			memcpy(port, &p_aenc_data->out_port_def,
			       sizeof(mm_param_port_def));
		else
			error = MM_ERROR_BAD_PARAMETER;
		break;
	}
	case MM_INDEX_PARAM_AUDIO_ENCODER_HANDLE: {
		mm_param_handle *handle = (mm_param_handle *)p_param;
		if (handle->id < 0 || handle->id >= p_aenc_data->chn_num) {
			error = MM_ERROR_BAD_PARAMETER;
			handle->handle = NULL;
			break;
		}
		handle->handle = p_aenc_data->encoder[handle->id];
		break;
	}
	default:
		error = MM_ERROR_UNSUPPORT;
		break;
	}

	return error;
}

static s32 mm_aenc_set_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				 void *p_param)
{
	mm_aenc_data *p_aenc_data;
	s32 error = MM_ERROR_NONE;

	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_component)->p_comp_private);
	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == AENC_PORT_IN_INDEX) {
			p_aenc_data->enc_cfg.channels =
				port->format.audio.channels;
			p_aenc_data->enc_cfg.sample_rate =
				port->format.audio.sample_rate;
			p_aenc_data->enc_cfg.bits_per_sample = 16;
		}
		break;
	}

	case MM_INDEX_PARAM_AUDIO_DEV_NUM:
		p_aenc_data->dev_num = ((mm_param_u32 *)p_param)->u32;
		p_aenc_data->chn_num = p_aenc_data->dev_num;
		break;

	case MM_INDEX_PARAM_PRINT_DEBUG_INFO: {
		p_aenc_data->debug_en = ((mm_param_u32 *)p_param)->u32;
		mm_aenc_show_debug_info(p_aenc_data);
		break;
	}
	default:
		break;
	}
	return error;
}

static s32 mm_aenc_get_state(mm_handle h_component, MM_STATE_TYPE *p_state)
{
	mm_aenc_data *p_aenc_data;
	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_component)->p_comp_private);

	pthread_mutex_lock(&p_aenc_data->state_lock);
	*p_state = p_aenc_data->state;
	pthread_mutex_unlock(&p_aenc_data->state_lock);

	return MM_ERROR_NONE;
}

static s32 mm_aenc_bind_request(mm_handle h_comp, u32 port,
				mm_handle h_bind_comp, u32 bind_port)
{
	s32 error = MM_ERROR_NONE;
	mm_bind_info *p_bind_info;
	mm_aenc_data *p_aenc_data;
	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_comp)->p_comp_private);

	if (p_aenc_data->state != MM_STATE_LOADED) {
		loge("Component is not in MM_STATE_LOADED");
		return MM_ERROR_INVALID_STATE;
	}

	if (port == AENC_PORT_IN_INDEX) {
		p_bind_info = &p_aenc_data->in_port_bind;
	} else if (port == AENC_PORT_OUT_INDEX) {
		p_bind_info = &p_aenc_data->out_port_bind;
	} else {
		loge("component can not find port :%d\n", port);
		return MM_ERROR_BAD_PARAMETER;
	}

	if (NULL == h_bind_comp && 0 == bind_port) {
		p_bind_info->flag = MM_FALSE;
		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_comp;
		return MM_ERROR_NONE;
	}

	p_bind_info->bind_port_index = bind_port;
	p_bind_info->p_bind_comp = h_bind_comp;
	p_bind_info->flag = MM_TRUE;
	return error;
}

static s32 mm_aenc_set_callback(mm_handle h_component, mm_callback *p_callback,
				void *p_app_data)
{
	mm_aenc_data *p_aenc_data;
	p_aenc_data =
		(mm_aenc_data *)(((mm_component *)h_component)->p_comp_private);
	p_aenc_data->p_callback = p_callback;
	p_aenc_data->p_app_data = p_app_data;
	return MM_ERROR_NONE;
}

static s32 mm_aenc_create_encoder(mm_aenc_data *p_aenc_data)
{
	if (!p_aenc_data || p_aenc_data->chn_num <= 0)
		return MM_ERROR_INSUFFICIENT_RESOURCES;

	for (int i = 0; i < p_aenc_data->chn_num; i++) {
		p_aenc_data->encoder[i] =
			aic_audio_encoder_create(p_aenc_data->codec_type);
		if (!p_aenc_data->encoder[i]) {
			loge("Failed to create audio encoder failed");
			return MM_ERROR_INSUFFICIENT_RESOURCES;
		}

		/* apply config defaults if not yet set */
		if (!p_aenc_data->enc_cfg.channels)
			p_aenc_data->enc_cfg.channels = 1;
		if (!p_aenc_data->enc_cfg.sample_rate)
			p_aenc_data->enc_cfg.sample_rate = 32000;
		p_aenc_data->enc_cfg.bits_per_sample = 16;
		p_aenc_data->enc_cfg.packet_buffer_size = 8 * 1024;
		p_aenc_data->enc_cfg.packet_count = 16;
		p_aenc_data->enc_cfg.frame_count = 16;

		if (aic_audio_encoder_init(p_aenc_data->encoder[i],
					&p_aenc_data->enc_cfg) < 0) {
			loge("Failed to init audio encoder");
			aic_audio_encoder_destroy(p_aenc_data->encoder[i]);
			p_aenc_data->encoder[i] = NULL;
			return MM_ERROR_INSUFFICIENT_RESOURCES;
		}

		logi("create audio encoder success.");
	}

	return MM_ERROR_NONE;
}

static s32 mm_aenc_destroy_encoder(mm_aenc_data *p_aenc_data)
{
	if (!p_aenc_data || p_aenc_data->chn_num <= 0)
		return MM_ERROR_NONE;
	for (int i = 0; i < p_aenc_data->chn_num; i++) {
		aic_audio_encoder_destroy(p_aenc_data->encoder[i]);
		p_aenc_data->encoder[i] = NULL;
	}
	return MM_ERROR_NONE;
}

static void mm_aenc_show_debug_info(mm_aenc_data *p_aenc_data)
{
	if (!p_aenc_data->debug_en)
		return;

	printf("**************************Aenc comp info***************************\n");
	printf("\nEncode: enc_ok    enc_fail\n");
	for (int i = 0; i < p_aenc_data->chn_num; i++)
		printf("chn%d:   %6u    %8u\n", i, p_aenc_data->frame_info[i].encode_ok_num,
		       p_aenc_data->frame_info[i].encode_fail_num);
	printf("\nstate: %s\n", mm_component_sta_to_str(p_aenc_data->state));
	printf("\n");
}

s32 mm_aenc_component_deinit(mm_handle h_component)
{
	mm_component *p_comp;
	mm_aenc_data *p_aenc_data;
	struct aic_message msg;
	s32 error = MM_ERROR_NONE;

	p_comp = (mm_component *)h_component;
	p_aenc_data = (mm_aenc_data *)p_comp->p_comp_private;

	pthread_mutex_lock(&p_aenc_data->state_lock);
	if (p_aenc_data->state != MM_STATE_LOADED) {
		logw("component is in %d, not in LOADED", p_aenc_data->state);
		pthread_mutex_unlock(&p_aenc_data->state_lock);
		return MM_ERROR_INVALID_STATE;
	}
	pthread_mutex_unlock(&p_aenc_data->state_lock);

	msg.message_id = MM_COMMAND_STOP;
	msg.data_size = 0;
	aic_msg_put(&p_aenc_data->msg, &msg);
	mpp_thread_delete(p_aenc_data->thread_handle);

	mm_aenc_destroy_encoder(p_aenc_data);
	pthread_mutex_destroy(&p_aenc_data->state_lock);
	aic_msg_destroy(&p_aenc_data->msg);

	mpp_free(p_aenc_data);
	p_comp->p_comp_private = NULL;
	return error;
}

s32 mm_aenc_component_init(mm_handle h_component)
{
	mm_component *p_comp;
	mm_aenc_data *p_aenc_data;
	s32 error = MM_ERROR_NONE;
	s8 msg_create = 0;
	s8 state_lock_init = 0;

	p_comp = (mm_component *)h_component;

	p_aenc_data = (mm_aenc_data *)mpp_alloc(sizeof(mm_aenc_data));
	if (NULL == p_aenc_data) {
		loge("mpp_alloc(mm_aenc_data) fail!");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	memset(p_aenc_data, 0, sizeof(mm_aenc_data));
	p_comp->p_comp_private = (void *)p_aenc_data;
	p_aenc_data->state = MM_STATE_LOADED;
	p_aenc_data->h_self = p_comp;

	p_comp->set_callback = mm_aenc_set_callback;
	p_comp->send_command = mm_aenc_send_command;
	p_comp->get_state = mm_aenc_get_state;
	p_comp->get_parameter = mm_aenc_get_parameter;
	p_comp->set_parameter = mm_aenc_set_parameter;
	p_comp->bind_request = mm_aenc_bind_request;
	p_comp->deinit = mm_aenc_component_deinit;
	p_comp->giveback_buffer = NULL;
	p_comp->get_config = NULL;
	p_comp->set_config = NULL;
	p_comp->send_buffer = NULL;

	p_aenc_data->in_port_def.port_index = AENC_PORT_IN_INDEX;
	p_aenc_data->in_port_def.enable = MM_TRUE;
	p_aenc_data->in_port_def.dir = MM_DIR_INPUT;

	p_aenc_data->out_port_def.port_index = AENC_PORT_OUT_INDEX;
	p_aenc_data->out_port_def.enable = MM_TRUE;
	p_aenc_data->out_port_def.dir = MM_DIR_OUTPUT;
	p_aenc_data->codec_type = MPP_CODEC_AUDIO_ENCODER_MP3;

	if (pthread_mutex_init(&p_aenc_data->state_lock, NULL)) {
		loge("pthread_mutex_init fail!");
		goto _EXIT;
	}
	state_lock_init = 1;

	if (aic_msg_create(&p_aenc_data->msg) < 0) {
		loge("aic_msg_create fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}
	msg_create = 1;

	p_aenc_data->thread_handle = mpp_thread_create("aenc", 0, 0,
		mm_aenc_component_thread, p_aenc_data);
	if (!p_aenc_data->thread_handle) {
		loge("mpp_thread_create aenc fail!");
		error = MM_ERROR_INSUFFICIENT_RESOURCES;
		goto _EXIT;
	}

	return error;

_EXIT:
	mm_aenc_destroy_encoder(p_aenc_data);
	if (state_lock_init)
		pthread_mutex_destroy(&p_aenc_data->state_lock);
	if (msg_create)
		aic_msg_destroy(&p_aenc_data->msg);
	if (p_aenc_data) {
		mpp_free(p_aenc_data);
		p_comp->p_comp_private = p_aenc_data = NULL;
	}
	return error;
}

static void mm_aenc_event_notify(mm_aenc_data *p_aenc_data, MM_EVENT_TYPE event,
				 u32 data1, u32 data2, void *p_event_data)
{
	if (p_aenc_data && p_aenc_data->p_callback &&
	    p_aenc_data->p_callback->event_handler) {
		p_aenc_data->p_callback->event_handler(p_aenc_data->h_self,
						       p_aenc_data->p_app_data,
						       event, data1, data2,
						       p_event_data);
	}
}

static void mm_aenc_state_change_to_invalid(mm_aenc_data *p_aenc_data)
{
	p_aenc_data->state = MM_STATE_INVALID;
	mm_aenc_event_notify(p_aenc_data, MM_EVENT_ERROR,
			     MM_ERROR_INVALID_STATE, 0, NULL);
	mm_aenc_event_notify(p_aenc_data, MM_EVENT_CMD_COMPLETE,
			     MM_COMMAND_STATE_SET, p_aenc_data->state, NULL);
}

static void mm_aenc_state_change_to_loaded(mm_aenc_data *p_aenc_data)
{
	if (p_aenc_data->state != MM_STATE_IDLE &&
	    p_aenc_data->state != MM_STATE_EXECUTING &&
	    p_aenc_data->state != MM_STATE_PAUSE) {
		mm_aenc_event_notify(p_aenc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_aenc_data->state, NULL);
		return;
	}
	p_aenc_data->state = MM_STATE_LOADED;
	mm_aenc_event_notify(p_aenc_data, MM_EVENT_CMD_COMPLETE,
			     MM_COMMAND_STATE_SET, p_aenc_data->state, NULL);
}

static void mm_aenc_state_change_to_idle(mm_aenc_data *p_aenc_data)
{
	if (p_aenc_data->state != MM_STATE_EXECUTING &&
	    p_aenc_data->state != MM_STATE_LOADED &&
	    p_aenc_data->state != MM_STATE_PAUSE) {
		loge("wrong aenc state:%s",
            mm_component_sta_to_str(p_aenc_data->state));
		goto fail;
	}

	if (p_aenc_data->state == MM_STATE_LOADED) {
		if (mm_aenc_create_encoder(p_aenc_data)) {
			loge("create audio encoder failed");
			goto fail;
		}
	}
	p_aenc_data->state = MM_STATE_IDLE;
	mm_aenc_event_notify(p_aenc_data, MM_EVENT_CMD_COMPLETE,
			     MM_COMMAND_STATE_SET, p_aenc_data->state, NULL);
	return;

fail:
	mm_aenc_event_notify(p_aenc_data, MM_EVENT_ERROR,
			     MM_ERROR_INCORRECT_STATE_TRANSITION,
			     p_aenc_data->state, NULL);
}

static void mm_aenc_state_change_to_executing(mm_aenc_data *p_aenc_data)
{
	if (MM_STATE_IDLE != p_aenc_data->state) {
		mm_aenc_event_notify(p_aenc_data, MM_EVENT_ERROR,
				     MM_ERROR_INCORRECT_STATE_TRANSITION,
				     p_aenc_data->state, NULL);
		return;
	}
	p_aenc_data->state = MM_STATE_EXECUTING;
}

static int mm_aenc_component_process_cmd(mm_aenc_data *p_aenc_data)
{
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 cmd_data;
	struct aic_message message;

	if (aic_msg_get(&p_aenc_data->msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_aenc_data->state_lock);
			if (p_aenc_data->state == (MM_STATE_TYPE)(cmd_data)) {
				mm_aenc_event_notify(p_aenc_data,
						     MM_EVENT_ERROR,
						     MM_ERROR_SAME_STATE, 0,
						     NULL);
				pthread_mutex_unlock(&p_aenc_data->state_lock);
				goto CMD_EXIT;
			}
			switch ((MM_STATE_TYPE)(cmd_data)) {
			case MM_STATE_INVALID:
				mm_aenc_state_change_to_invalid(p_aenc_data);
				break;
			case MM_STATE_LOADED:
				mm_aenc_state_change_to_loaded(p_aenc_data);
				break;
			case MM_STATE_IDLE:
				mm_aenc_state_change_to_idle(p_aenc_data);
				break;
			case MM_STATE_EXECUTING:
				mm_aenc_state_change_to_executing(p_aenc_data);
				break;
			default:
				break;
			}
			pthread_mutex_unlock(&p_aenc_data->state_lock);
		} else if (MM_COMMAND_STOP == cmd) {
			logi("mm_aenc_component_thread ready to exit!!!");
			goto CMD_EXIT;
		}
	}

CMD_EXIT:
	return cmd;
}

static void mm_aenc_wkup_muxer(mm_aenc_data *p_aenc_data)
{
	if (!p_aenc_data || !p_aenc_data->out_port_bind.p_bind_comp)
		return;

	mm_send_command(p_aenc_data->out_port_bind.p_bind_comp,
		MM_COMMAND_WKUP, 0, NULL);
}

static void mm_aenc_component_thread(void *p_thread_data)
{
	mm_aenc_data *p_aenc_data = (mm_aenc_data *)p_thread_data;
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 ret, i;

	while (1) {
		cmd = mm_aenc_component_process_cmd(p_aenc_data);
		if (MM_COMMAND_STATE_SET == cmd)
			continue;
		if (MM_COMMAND_STOP == cmd)
			goto _EXIT;

		if (p_aenc_data->state != MM_STATE_EXECUTING ||
		    !p_aenc_data->encoder[0]) {
			aic_msg_wait_new_msg(&p_aenc_data->msg, 0);
			continue;
		}

		/* do encode */
		for (i = 0; i < p_aenc_data->chn_num; i++) {
			ret = aic_audio_encoder_encode(p_aenc_data->encoder[i]);
			if (ret == 0) {
				p_aenc_data->frame_info[i].encode_ok_num++;
				mm_aenc_wkup_muxer(p_aenc_data);
			} else if (ret == ENC_NO_EMPTY_PACKET || ret == ENC_NO_READY_FRAME) {
				p_aenc_data->frame_info[i].encode_fail_num++;
				mm_aenc_wkup_muxer(p_aenc_data);
				aic_msg_wait_new_msg(&p_aenc_data->msg, 20000);
			} else {
				p_aenc_data->frame_info[i].encode_fail_num++;
				aic_msg_wait_new_msg(&p_aenc_data->msg, 0);
			}
		}
	}

_EXIT:
	return;
}
