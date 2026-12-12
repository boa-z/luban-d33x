/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: middle media ain component — audio capture, feeds encoder
 *
 *  Pipeline:  ain --> aenc --> muxer
 *             cap    encode   get_pkt + write
 */

#include "mm_ain_component.h"
#include "aic_audio_in.h"
#include "aic_audio_encoder.h"
#include "audio_frame_manager.h"
#include "audio_packet_manager.h"
#include "aic_message.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"
#include "mpp_thread.h"
#include <pthread.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

typedef struct mm_ain_frame_info {
	u32 cap_ok, cap_fail;
	u32 send_ok, send_fail;
} mm_ain_frame_info;

typedef struct mm_ain_data {
	MM_STATE_TYPE state;
	pthread_mutex_t state_lock;
	mm_callback *p_callback;
	void *p_app_data;
	mm_handle h_self;

	mm_param_port_def out_port_def;
	mm_bind_info out_port_bind;

	mpp_thread_t thread_handle;
	struct aic_message_queue msg;

	struct aic_ain *ain_handle[AIC_AIN_DEV_NUM_MAX];
	struct aic_ain_attr ain_attr;
	struct aic_ain_caps ain_caps;
	int dev_num;
	int pcm_bytes;

	mm_ain_frame_info frame_info;
	MM_BOOL debug_en;
} mm_ain_data;

static void mm_ain_component_thread(void *p_thread_data);
static void mm_ain_show_debug_info(mm_ain_data *p_in_data);

static s32 mm_ain_set_command(mm_handle h, MM_COMMAND_TYPE cmd, u32 param,
			      void *data)
{
	mm_ain_data *d = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	struct aic_message msg = { .message_id = cmd, .param = param };
	aic_msg_put(&d->msg, &msg);
	return MM_ERROR_NONE;
}

static s32 mm_ain_get_parameter(mm_handle h, MM_INDEX_TYPE idx, void *p)
{
	mm_ain_data *d = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	switch (idx) {
		case MM_INDEX_PARAM_PORT_DEFINITION: {
			mm_param_port_def *port = (mm_param_port_def *)p;
			if (port->port_index == AIN_PORT_OUT_INDEX)
				memcpy(port, &d->out_port_def, sizeof(*port));
			else
				return MM_ERROR_BAD_PARAMETER;
			break;
		}
		case MM_INDEX_PARAM_AUDIO_DEV_NUM: {
			mm_param_u32 * param = (mm_param_u32 *)p;
			if (param->u32 > d->ain_caps.max_devices) {
				loge("Invalid ain max devices %d", d->ain_caps.max_devices);
				return MM_ERROR_BAD_PARAMETER;
			}
			param->u32 = d->ain_caps.max_devices;
			break;
		}
		default:
			return MM_ERROR_UNSUPPORT;
	}
	return MM_ERROR_NONE;
}

static s32 mm_ain_set_parameter(mm_handle h, MM_INDEX_TYPE idx, void *p)
{
	mm_ain_data *d = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	switch (idx) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p;
		if (port->port_index == AIN_PORT_OUT_INDEX) {
			d->ain_attr.channels = port->format.audio.channels;
			d->ain_attr.sample_rate = port->format.audio.sample_rate;
		}
		break;
	}
	case MM_INDEX_PARAM_AUDIO_DEV_NUM:
		d->dev_num = ((mm_param_u32 *)p)->u32;
		break;

	case MM_INDEX_PARAM_PRINT_DEBUG_INFO:
		d->debug_en = ((mm_param_u32 *)p)->u32;
		mm_ain_show_debug_info(d);
		break;
	default:
		break;
	}
	return MM_ERROR_NONE;
}

static s32 mm_ain_get_state(mm_handle h, MM_STATE_TYPE *st)
{
	mm_ain_data *d = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	pthread_mutex_lock(&d->state_lock);
	*st = d->state;
	pthread_mutex_unlock(&d->state_lock);
	return MM_ERROR_NONE;
}

static s32 mm_ain_bind_request(mm_handle h, u32 port, mm_handle h_bind,
			       u32 bind_port)
{
	mm_ain_data *d = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	if (d->state != MM_STATE_LOADED)
		return MM_ERROR_INVALID_STATE;
	if (port != AIN_PORT_OUT_INDEX)
		return MM_ERROR_BAD_PARAMETER;
	if (!h_bind && !bind_port) {
		d->out_port_bind.flag = MM_FALSE;
		return MM_ERROR_NONE;
	}
	d->out_port_bind.bind_port_index = bind_port;
	d->out_port_bind.p_bind_comp = h_bind;
	d->out_port_bind.flag = MM_TRUE;

	return MM_ERROR_NONE;
}

static s32 mm_ain_set_callback(mm_handle h, mm_callback *cb, void *app)
{
	mm_ain_data *p_ain_data;

	if (!h || !((mm_component *)h)->p_comp_private) {
		return MM_ERROR_NULL_POINTER;
	}

	p_ain_data = (mm_ain_data *)(((mm_component *)h)->p_comp_private);
	p_ain_data->p_callback = cb;
	p_ain_data->p_app_data = app;
	return MM_ERROR_NONE;
}

static s32 mm_ain_deinit(mm_ain_data *p_ain_data)
{
	if (!p_ain_data || p_ain_data->dev_num <= 0)
		return MM_ERROR_BAD_PARAMETER;

	for (int i = 0; i < p_ain_data->dev_num; i++) {
		if (!p_ain_data->ain_handle[i])
			continue;
		aic_ain_destroy(p_ain_data->ain_handle[i]);
		p_ain_data->ain_handle[i] = NULL;
	}

	return MM_ERROR_NONE;
}

static void *mm_ain_get_encoder_handle(mm_ain_data *p_ain_data, int dev_id)
{
	mm_param_handle enc_handle;
	mm_handle h_aenc_bind;

	if (!p_ain_data || !p_ain_data->out_port_bind.p_bind_comp)
		return NULL;

	if (dev_id < 0 || dev_id >= p_ain_data->dev_num)
		return NULL;

	h_aenc_bind = p_ain_data->out_port_bind.p_bind_comp;
	enc_handle.id = dev_id;
	enc_handle.handle = NULL;
	mm_get_parameter(h_aenc_bind, MM_INDEX_PARAM_AUDIO_ENCODER_HANDLE, &enc_handle);
	mm_get_parameter(h_aenc_bind, MM_INDEX_PARAM_AUDIO_ENCODER_HANDLE, (void *)&enc_handle);
	if (enc_handle.handle == NULL) {
		logd("get audio encoder is null");
		return NULL;
	}
	return enc_handle.handle;
}

static s32 mm_ain_init(mm_ain_data *p_ain_data)
{
	char dev_name[32] = {0};
	s32 ret = 0, i;

	if (!p_ain_data || p_ain_data->dev_num <= 0)
		return MM_ERROR_NULL_POINTER;

	if (p_ain_data->ain_attr.channels <= 0)
		p_ain_data->ain_attr.channels = 1;
	if (p_ain_data->ain_attr.sample_rate <= 0)
		p_ain_data->ain_attr.sample_rate = 32000;
	p_ain_data->ain_attr.bits_per_sample = 16;
	p_ain_data->ain_attr.period_frames = 1152;
	p_ain_data->ain_attr.period_count = 4;
	p_ain_data->pcm_bytes = p_ain_data->ain_attr.period_frames *
				p_ain_data->ain_attr.channels *
				(p_ain_data->ain_attr.bits_per_sample / 8);

	for (i = 0; i < p_ain_data->dev_num; i++) {
		ret = aic_ain_create(&p_ain_data->ain_handle[i]);
		if (ret < 0 || !p_ain_data->ain_handle[i]) {
			loge("create audio capture %d failed", i);
			goto fail;
		}
		
		snprintf(dev_name, sizeof(dev_name), "hw:0,%d", i + 1);
		ret = aic_ain_init(p_ain_data->ain_handle[i],
					dev_name);
		if (ret < 0) {
			loge("init audio dev %s failed %d", dev_name, ret);
			goto fail;
		}

		ret = aic_ain_set_attr(p_ain_data->ain_handle[i],
						&p_ain_data->ain_attr);
		if (ret < 0) {
			loge("set audio capture attr failed %d", ret);
			goto fail;
		}
	}

	logi("create audio capture success.");

	return MM_ERROR_NONE;

fail:
	mm_ain_deinit(p_ain_data);
	return MM_ERROR_INSUFFICIENT_RESOURCES;
}

static void mm_ain_show_debug_info(mm_ain_data *p_in_data)
{
	if (!p_in_data->debug_en)
		return;

	printf("**************************Ain comp info***************************\n");
	printf("\nFrame:  cap_ok    cap_fail  send_ok    send_fail\n");
	printf("\t%6u    %8u    %7u    %9u\n",
	       p_in_data->frame_info.cap_ok,
	       p_in_data->frame_info.cap_fail,
	       p_in_data->frame_info.send_ok,
	       p_in_data->frame_info.send_fail);
	printf("\nstate: %s\n", mm_component_sta_to_str(p_in_data->state));
	printf("\n");
}

static void mm_ain_event_notify(mm_ain_data *p_ain_data, MM_EVENT_TYPE event,
				u32 data1, u32 data2, void *p_event_data)
{
	if (!p_ain_data || !p_ain_data->p_callback ||
	    !p_ain_data->p_callback->event_handler)
		return;

	p_ain_data->p_callback->event_handler(p_ain_data->h_self,
					      p_ain_data->p_app_data,
					      event, data1, data2,
					      p_event_data);
}

static void mm_ain_state_change_to_invalid(mm_ain_data *p_ain_data)
{
	p_ain_data->state = MM_STATE_INVALID;
	mm_ain_event_notify(p_ain_data, MM_EVENT_ERROR,
			    MM_ERROR_INVALID_STATE, 0, NULL);
	mm_ain_event_notify(p_ain_data, MM_EVENT_CMD_COMPLETE,
			    MM_COMMAND_STATE_SET, p_ain_data->state, NULL);
}

static void mm_ain_state_change_to_loaded(mm_ain_data *p_ain_data)
{
	if (p_ain_data->state != MM_STATE_IDLE &&
	    p_ain_data->state != MM_STATE_EXECUTING &&
	    p_ain_data->state != MM_STATE_PAUSE) {
		mm_ain_event_notify(p_ain_data, MM_EVENT_ERROR,
				    MM_ERROR_INCORRECT_STATE_TRANSITION,
				    p_ain_data->state, NULL);
		return;
	}
	p_ain_data->state = MM_STATE_LOADED;
	mm_ain_event_notify(p_ain_data, MM_EVENT_CMD_COMPLETE,
			    MM_COMMAND_STATE_SET, p_ain_data->state, NULL);
}

static void mm_ain_state_change_to_idle(mm_ain_data *p_ain_data)
{
	if (p_ain_data->state != MM_STATE_EXECUTING &&
	    p_ain_data->state != MM_STATE_LOADED &&
	    p_ain_data->state != MM_STATE_PAUSE) {
		loge("wrong ain state: %s",
            mm_component_sta_to_str(p_ain_data->state));
		goto fail;
	}

	if (p_ain_data->state == MM_STATE_LOADED) {
		if (mm_ain_init(p_ain_data)) {
			loge("init audio capture failed.");
			goto fail;
		}
	}

	p_ain_data->state = MM_STATE_IDLE;
	mm_ain_event_notify(p_ain_data, MM_EVENT_CMD_COMPLETE,
			    MM_COMMAND_STATE_SET, p_ain_data->state, NULL);
	return;

fail:
	mm_ain_event_notify(p_ain_data, MM_EVENT_ERROR,
			    MM_ERROR_INCORRECT_STATE_TRANSITION,
			    p_ain_data->state, NULL);
}

static void mm_ain_state_change_to_executing(mm_ain_data *p_ain_data)
{
	if (MM_STATE_IDLE != p_ain_data->state &&
	    MM_STATE_PAUSE != p_ain_data->state) {
		mm_ain_event_notify(p_ain_data, MM_EVENT_ERROR,
				    MM_ERROR_INCORRECT_STATE_TRANSITION,
				    p_ain_data->state, NULL);
		return;
	}
	p_ain_data->state = MM_STATE_EXECUTING;
}

static int mm_ain_component_process_cmd(mm_ain_data *p_ain_data)
{
	s32 cmd = MM_COMMAND_UNKNOWN;
	struct aic_message message;
	s32 cmd_data;

	if (aic_msg_get(&p_ain_data->msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_ain_data->state_lock);
			if (p_ain_data->state == (MM_STATE_TYPE)(cmd_data)) {
				mm_ain_event_notify(p_ain_data,
						    MM_EVENT_ERROR,
						    MM_ERROR_SAME_STATE, 0,
						    NULL);
				pthread_mutex_unlock(&p_ain_data->state_lock);
				goto _exit;
			}
			switch ((MM_STATE_TYPE)(cmd_data)) {
			case MM_STATE_INVALID:
				mm_ain_state_change_to_invalid(p_ain_data);
				break;
			case MM_STATE_LOADED:
				mm_ain_state_change_to_loaded(p_ain_data);
				break;
			case MM_STATE_IDLE:
				mm_ain_state_change_to_idle(p_ain_data);
				break;
			case MM_STATE_EXECUTING:
				mm_ain_state_change_to_executing(p_ain_data);
				break;
			default:
				break;
			}
			pthread_mutex_unlock(&p_ain_data->state_lock);
		} else if (MM_COMMAND_STOP == cmd) {
			logi("mm_ain_component_thread ready to exit!!!");
			goto _exit;
		}
	}

_exit:
	return cmd;
}

static void mm_ain_wkup_aenc(mm_ain_data *p_ain_data)
{
	if (!p_ain_data || !p_ain_data->out_port_bind.p_bind_comp)
		return;

	mm_send_command(p_ain_data->out_port_bind.p_bind_comp,
		MM_COMMAND_WKUP, 0, NULL);
}

static void mm_ain_component_thread(void *p)
{
	mm_ain_data *p_ain_data = (mm_ain_data *)p;
	struct aic_audio_encoder *encoder;
	struct aic_audio_frame *frame;
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 size, i;

	while (1) {
		cmd = mm_ain_component_process_cmd(p_ain_data);
		if (MM_COMMAND_STATE_SET == cmd)
			continue;
		if (MM_COMMAND_STOP == cmd)
			goto _exit;

		if (p_ain_data->state != MM_STATE_EXECUTING) {
			aic_msg_wait_new_msg(&p_ain_data->msg, 0);
			continue;
		}

		for (i = 0; i < p_ain_data->dev_num; i++) {
			encoder = mm_ain_get_encoder_handle(p_ain_data, i);
			if (!encoder) {
				aic_msg_wait_new_msg(&p_ain_data->msg, 0);
				continue;
			}
			frame = aic_audio_encoder_get_pcm_frame(encoder);
			if (!frame) {
				aic_msg_wait_new_msg(&p_ain_data->msg, 5000);
				continue;
			}
			/* capture PCM from ALSA */
			size = aic_ain_read(p_ain_data->ain_handle[i],
					      frame->data,
					      p_ain_data->pcm_bytes);
			if (size <= 0) {
				p_ain_data->frame_info.cap_fail++;
				aic_audio_encoder_reclaim_pcm_frame(encoder, frame);
				aic_msg_wait_new_msg(&p_ain_data->msg, 5000);
				continue;
			}
			p_ain_data->frame_info.cap_ok++;
			frame->size = size;
			frame->pts = mpp_get_time_us();

			/* send filled frame to encoder */
			if (aic_audio_encoder_put_pcm_frame(encoder,
						    frame) == 0) {
				p_ain_data->frame_info.send_ok++;
				mm_ain_wkup_aenc(p_ain_data);
			} else {
				p_ain_data->frame_info.send_fail++;
			}
		}
	}

_exit:
	return;
}

s32 mm_ain_component_deinit(mm_handle h)
{
	mm_component *comp = (mm_component *)h;
	mm_ain_data *p_vin_data = (mm_ain_data *)comp->p_comp_private;
	struct aic_message msg;

	pthread_mutex_lock(&p_vin_data->state_lock);
	if (p_vin_data->state != MM_STATE_LOADED) {
		pthread_mutex_unlock(&p_vin_data->state_lock);
		return MM_ERROR_INVALID_STATE;
	}
	pthread_mutex_unlock(&p_vin_data->state_lock);
	msg.message_id = MM_COMMAND_STOP;
	msg.data_size = 0;
	aic_msg_put(&p_vin_data->msg, &msg);
	mpp_thread_delete(p_vin_data->thread_handle);

	pthread_mutex_destroy(&p_vin_data->state_lock);

	mm_ain_deinit(p_vin_data);

	aic_msg_destroy(&p_vin_data->msg);
	mpp_free(p_vin_data);
	comp->p_comp_private = NULL;
	return MM_ERROR_NONE;
}

s32 mm_ain_component_init(mm_handle h)
{
	mm_component *comp = (mm_component *)h;
	mm_ain_data *p_ain_data;
	int lock_ok = 0, msg_ok = 0;

	p_ain_data = (mm_ain_data *)mpp_alloc(sizeof(mm_ain_data));
	if (!p_ain_data)
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	memset(p_ain_data, 0, sizeof(mm_ain_data));

	comp->p_comp_private = p_ain_data;
	p_ain_data->state = MM_STATE_LOADED;
	p_ain_data->h_self = comp;

	comp->set_callback = mm_ain_set_callback;
	comp->send_command = mm_ain_set_command;
	comp->get_state = mm_ain_get_state;
	comp->get_parameter = mm_ain_get_parameter;
	comp->set_parameter = mm_ain_set_parameter;
	comp->bind_request = mm_ain_bind_request;
	comp->deinit = mm_ain_component_deinit;
	comp->get_config = NULL;
	comp->set_config = NULL;
	comp->send_buffer = NULL;
	comp->giveback_buffer = NULL;

	p_ain_data->out_port_def.port_index = AIN_PORT_OUT_INDEX;
	p_ain_data->out_port_def.enable = MM_TRUE;
	p_ain_data->out_port_def.dir = MM_DIR_OUTPUT;

	if (aic_ain_get_capacity(&p_ain_data->ain_caps)) {
		loge("get ain caps failed.");
		goto fail;
	}

	if (pthread_mutex_init(&p_ain_data->state_lock, NULL))
		goto fail;
	lock_ok = 1;

	if (aic_msg_create(&p_ain_data->msg) < 0)
		goto fail;
	msg_ok = 1;

	p_ain_data->thread_handle = mpp_thread_create("ain", 0, 0,
		mm_ain_component_thread, p_ain_data);
	if (!p_ain_data->thread_handle) {
		loge("create ain thread failed.");
		goto fail;
	}

	return MM_ERROR_NONE;

fail:
	if (msg_ok)
		aic_msg_destroy(&p_ain_data->msg);
	if (lock_ok)
		pthread_mutex_destroy(&p_ain_data->state_lock);
	mpp_free(p_ain_data);
	comp->p_comp_private = NULL;
	return MM_ERROR_INSUFFICIENT_RESOURCES;
}
