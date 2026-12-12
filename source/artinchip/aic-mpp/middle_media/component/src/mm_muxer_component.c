/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: middle media muxer component
 */
#include "mm_muxer_component.h"
#include "aic_message.h"
#include "aic_muxer.h"
#include "aic_storage.h"
#include "aic_audio_encoder.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"
#include "mpp_thread.h"
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/stat.h>

#define MUXER_MAX_PATH_SIZE (MM_MIN_STRINGNAME_SIZE + 144)
#define MUXER_TMP_PATH_SIZE (MUXER_MAX_PATH_SIZE + 8)

typedef struct mm_muxer_packet_info {
	u32 get_ok_num;
	u32 get_fail_num;
	u32 put_ok_num;
	u32 put_fail_num;
	u32 write_ok_num;
	u32 write_fail_num;
} mm_muxer_packet_info;

typedef struct mm_muxer_perf_info {
	u64 tm_write_start;
	u64 tm_write_end;
	u64 total_write_tm;
	u32 total_cnt;
	u64 total_bytes;
	u64 last_write_tm;
} mm_muxer_perf_info;

struct muxer_chn {
	void *priv_data;
	struct aic_muxer *muxer_handle;
	struct aic_av_media_info media_info;
	u32 max_duration;
	int64_t last_pkt_pts;
	int64_t last_apkt_pts;
	MM_BOOL snapshot_en;
	u8 path[MM_MIN_STRINGNAME_SIZE];
	char cur_file_path[MUXER_MAX_PATH_SIZE];
	char temp_file_path[MUXER_TMP_PATH_SIZE];
	int64_t cur_start_time;
	MM_STATE_TYPE state;
	pthread_mutex_t state_lock;
	struct aic_message_queue msg;
	s8 chn_id;
	s8 create_file_flag;
	s8 create_lock;
	s8 create_msg;
	mpp_thread_t thread_muxer;
};

typedef struct mm_muxer_data {
	mm_callback *p_callback;
	pthread_mutex_t event_lock;
	void *p_app_data;
	mm_handle h_self;
	mm_port_param port_param;
	int dev_num;
	int chn_num;
	int audio_dev_num;
	int audio_chn_num;
	s32 muxer_type;
	MM_BOOL debug_en;
	struct aic_storage *storage;

	mm_param_port_def in_port_def[2];
	mm_bind_info in_port_bind[2];

	struct muxer_chn muxer[VENC_MAX_STRREAM_CHNS_NUM];
	mm_muxer_packet_info vpkt_info[VENC_MAX_STRREAM_CHNS_NUM];
	mm_muxer_packet_info apkt_info[VENC_MAX_STRREAM_CHNS_NUM];
	mm_muxer_perf_info perf_info[VENC_MAX_STRREAM_CHNS_NUM];
	mpp_thread_t thread_init;
	pthread_mutex_t thread_init_lock;
	mpp_sem_t sem_init;
} mm_muxer_data;

static void mm_muxer_component_thread(void *p_thread_data);
static void mm_muxer_show_debug_info(mm_muxer_data *p_muxer_data);

static s32 mm_muxer_set_command(mm_handle h_component, MM_COMMAND_TYPE cmd,
				u32 param1, void *p_cmd_data)
{
	mm_muxer_data *p_muxer_data;
	s32 error = MM_ERROR_NONE;
	struct aic_message msg;
	s32 i;
	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_component)->p_comp_private);
	msg.message_id = cmd;
	msg.param = param1;
	msg.data_size = 0;

	if (MM_COMMAND_WKUP == cmd) {
		if (param1 >= 0 && param1 < p_muxer_data->chn_num &&
		    p_muxer_data->muxer[param1].create_msg)
			aic_msg_put(&p_muxer_data->muxer[param1].msg, &msg);
		else
			loge("chn %d: msg is not created", param1);
	} else {
		for (i = 0; i < p_muxer_data->chn_num; i++)
			if (p_muxer_data->muxer[i].create_msg)
				aic_msg_put(&p_muxer_data->muxer[i].msg, &msg);
			else
				loge("chn %d: msg is not created", i);
	}

	return error;
}

static s32 mm_muxer_get_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				  void *p_param)
{
	mm_muxer_data *p_muxer_data;
	s32 error = MM_ERROR_NONE;
	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_component)->p_comp_private);

	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION: {
		mm_param_port_def *port = (mm_param_port_def *)p_param;
		if (port->port_index == MUX_PORT_VIDEO_INDEX) {
			memcpy(port,
			       &p_muxer_data->in_port_def[MUX_PORT_VIDEO_INDEX],
			       sizeof(mm_param_port_def));
		} else if (port->port_index == MUX_PORT_AUDIO_INDEX) {
			memcpy(port,
			       &p_muxer_data->in_port_def[MUX_PORT_AUDIO_INDEX],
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

static void set_media_info(mm_muxer_data *p_muxer_data, mm_param_port_def *port)
{
	struct aic_av_video_stream *video_stream;
	struct aic_av_audio_stream *audio_stream;
	mm_video_port_def *video_port;
	mm_audio_port_def *audio_port;

	for (int i = 0; i < p_muxer_data->chn_num; i++) {
		if (port->port_index == MUX_PORT_VIDEO_INDEX) {
			p_muxer_data->muxer[i].media_info.has_video = 1;
			video_port = &port->format.video;
			video_stream = &p_muxer_data->muxer[i].media_info.video_stream;
			video_stream->codec_type = video_port->codec_type;
			video_stream->width = video_port->frame_width;
			video_stream->height = video_port->frame_height;
			video_stream->frame_rate = video_port->framerate;
			video_stream->bit_rate = video_port->bitrate;
		} else if ((port->port_index == MUX_PORT_AUDIO_INDEX)) {
			if (i >= p_muxer_data->audio_chn_num) {
				p_muxer_data->muxer[i].media_info.has_audio = 0;
				continue;
			}
			p_muxer_data->muxer[i].media_info.has_audio = 1;
			audio_port = &port->format.audio;
			audio_stream = &p_muxer_data->muxer[i].media_info.audio_stream[0];
			audio_stream->codec_type = audio_port->codec_type;
			audio_stream->bit_rate = audio_port->bitrate;
			audio_stream->nb_channel = audio_port->channels;
			audio_stream->sample_rate = audio_port->sample_rate;
			audio_stream->bits_per_sample = 16;
		}
	}
}

static s32 mm_muxer_set_content_uri(mm_muxer_data *p_muxer_data,
				    mm_param_content_uri *p_contenturi)
{
	int i;

	if (!p_contenturi)
		return MM_ERROR_NULL_POINTER;
	if (sizeof(p_muxer_data->muxer[0].path) < p_contenturi->size) {
		loge("record url size is too long %d.", p_contenturi->size);
		return MM_ERROR_BAD_PARAMETER;
	}
	for (i = 0; i < p_muxer_data->chn_num; i++)
		memcpy(p_muxer_data->muxer[i].path, p_contenturi->content_uri,
		       p_contenturi->size);

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_record_file_info(mm_muxer_data *p_muxer_data,
					 mm_param_record_file_info *p_record_file)
{
	int i;

	if (!p_record_file)
		return MM_ERROR_NULL_POINTER;
	if (p_record_file->muxer_type != AIC_MUXER_TYPE_MP4) {
		loge("not suport muxer type, now only sup_port mp4");
		return MM_ERROR_BAD_PARAMETER;
	}
	p_muxer_data->muxer_type = p_record_file->muxer_type;
	for (i = 0; i < p_muxer_data->chn_num; i++)
		p_muxer_data->muxer[i].max_duration = p_record_file->duration;

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_debug_info(mm_muxer_data *p_muxer_data,
				   mm_param_u32 *p_debug)
{
	if (!p_debug)
		return MM_ERROR_NULL_POINTER;
	p_muxer_data->debug_en = p_debug->u32;
	mm_muxer_show_debug_info(p_muxer_data);

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_snapshot(mm_muxer_data *p_muxer_data)
{
	mm_component *h_venc_comp;
	int i;

	for (i = 0; i < p_muxer_data->chn_num; i++)
		p_muxer_data->muxer[i].snapshot_en = MM_TRUE;

	/* H264: the JPEG has to be encoded by VENC, ask it for one frame. */
	if (p_muxer_data->chn_num > 0 &&
	    p_muxer_data->muxer[0].media_info.video_stream.codec_type ==
	    MPP_CODEC_VIDEO_ENCODER_H264) {
		h_venc_comp =
			p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX].p_bind_comp;
		if (!h_venc_comp)
			return MM_ERROR_NULL_POINTER;
		mm_set_parameter(h_venc_comp,
				 MM_INDEX_VENDOR_VIDEO_ENC_CAPTURE, NULL);
	}

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_storage_handle(mm_muxer_data *p_muxer_data,
				       mm_param_storage_handle *p_storage)
{
	if (!p_storage)
		return MM_ERROR_NULL_POINTER;
	p_muxer_data->storage = (struct aic_storage *)p_storage->handle;

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_dev_num(mm_muxer_data *p_muxer_data,
				mm_param_u32 *p_dev_num)
{
	if (!p_dev_num)
		return MM_ERROR_NULL_POINTER;
	p_muxer_data->dev_num = p_dev_num->u32;
	p_muxer_data->chn_num = p_muxer_data->dev_num * VENC_MAIN_CHN_NUM;
	logi("dev_num %d, chn_num %d", p_muxer_data->dev_num,
	     p_muxer_data->chn_num);
	mpp_sem_signal(p_muxer_data->sem_init);

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_audio_dev_num(mm_muxer_data *p_muxer_data,
				      mm_param_u32 *p_audio_dev_num)
{
	if (!p_audio_dev_num)
		return MM_ERROR_NULL_POINTER;
	p_muxer_data->audio_dev_num = p_audio_dev_num->u32;
	p_muxer_data->audio_chn_num = p_muxer_data->audio_dev_num;
	logi("audio dev_num %d, chn_num %d", p_muxer_data->audio_dev_num,
	     p_muxer_data->audio_chn_num);

	return MM_ERROR_NONE;
}

static s32 mm_muxer_set_parameter(mm_handle h_component, MM_INDEX_TYPE index,
				  void *p_param)
{
	mm_muxer_data *p_muxer_data;
	s32 error = MM_ERROR_NONE;

	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_component)->p_comp_private);
	switch (index) {
	case MM_INDEX_PARAM_PORT_DEFINITION:
		set_media_info(p_muxer_data, (mm_param_port_def *)p_param);
		break;
	case MM_INDEX_PARAM_CONTENT_URI:
		error = mm_muxer_set_content_uri(p_muxer_data,
						 (mm_param_content_uri *)p_param);
		break;
	case MM_INDEX_VENDOR_MUXER_RECORD_FILE_INFO:
		error = mm_muxer_set_record_file_info(p_muxer_data,
						      (mm_param_record_file_info *)p_param);
		break;
	case MM_INDEX_PARAM_PRINT_DEBUG_INFO:
		error = mm_muxer_set_debug_info(p_muxer_data,
						(mm_param_u32 *)p_param);
		break;
	case MM_INDEX_VENDOR_VIDEO_ENC_CAPTURE:
		error = mm_muxer_set_snapshot(p_muxer_data);
		break;
	case MM_INDEX_VENDOR_STORAGE_HANDLE:
		error = mm_muxer_set_storage_handle(p_muxer_data,
						    (mm_param_storage_handle *)p_param);
		break;
	case MM_INDEX_PARAM_DEV_NUM:
		error = mm_muxer_set_dev_num(p_muxer_data,
					     (mm_param_u32 *)p_param);
		break;
	case MM_INDEX_PARAM_AUDIO_DEV_NUM:
		error = mm_muxer_set_audio_dev_num(p_muxer_data,
						   (mm_param_u32 *)p_param);
		break;
	default:
		break;
	}

	return error;
}

static s32 mm_muxer_get_config(mm_handle h_component, MM_INDEX_TYPE index,
			       void *p_config)
{
	s32 error = MM_ERROR_NONE;
	return error;
}

static s32 mm_muxer_set_config(mm_handle h_component, MM_INDEX_TYPE index,
			       void *p_config)
{
	s32 error = MM_ERROR_NONE;
	return error;
}

static s32 mm_muxer_get_vpacket(mm_muxer_data *p_muxer_data,
				struct mpp_packet *packet, int chn_id)
{
	mm_component *h_venc_comp = NULL;
	s32 ret = MM_ERROR_NONE;
	mm_buffer buffer = {0};

	h_venc_comp =
		p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX].p_bind_comp;
	if (h_venc_comp == NULL)
		return -MM_ERROR_NULL_POINTER;

	buffer.type = MM_BUFFER_DATA_PACKET;
	buffer.size = sizeof(mm_packet);
	buffer.packet.dev_id = chn_id;
	buffer.packet.stream_type = MM_STREAM_TYPE_STREAM;
	if (mm_get_buffer(h_venc_comp, &buffer)) {
		p_muxer_data->vpkt_info[chn_id].get_fail_num++;
		return ENC_NO_READY_PACKET;
	}

	memcpy(packet, &buffer.packet.mpp_packet, sizeof(struct mpp_packet));

	p_muxer_data->vpkt_info[chn_id].get_ok_num++;
	return ret;
}

static s32 mm_muxer_put_vpacket(mm_muxer_data *p_muxer_data,
				struct mpp_packet *packet, int chn_id)
{
	mm_component *h_venc_comp = NULL;
	mm_buffer buffer = {0};
	s32 ret = MM_ERROR_NONE;

	h_venc_comp =
		p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX].p_bind_comp;
	if (h_venc_comp == NULL) {
		logd("get h_venc_comp is null\n");
		return -MM_ERROR_NULL_POINTER;
	}

	buffer.type = MM_BUFFER_DATA_PACKET;
	buffer.size = sizeof(mm_packet);
	buffer.packet.dev_id = chn_id;
	buffer.packet.stream_type = MM_STREAM_TYPE_STREAM;
	memcpy(&buffer.packet.mpp_packet, packet, sizeof(struct mpp_packet));	
	if (mm_put_buffer(h_venc_comp, &buffer)) {
		return MM_ERROR_EMPTY_DATA;
	}
	
	p_muxer_data->vpkt_info[chn_id].put_ok_num++;
	return ret;
}

static s32 mm_muxer_get_state(mm_handle h_component, MM_STATE_TYPE *p_state)
{
	s32 error = MM_ERROR_NONE;
	mm_muxer_data *p_muxer_data;
	struct muxer_chn *p_muxer;

	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_component)->p_comp_private);

	p_muxer = &p_muxer_data->muxer[0];
	pthread_mutex_lock(&p_muxer->state_lock);
	*p_state = p_muxer->state;
	pthread_mutex_unlock(&p_muxer->state_lock);
	return error;
}

static s32 mm_muxer_bind_request(mm_handle h_comp, u32 port,
				 mm_handle h_bind_port, u32 bind_port)
{
	s32 error = MM_ERROR_NONE;
	mm_param_port_def *p_port;
	mm_bind_info *p_bind_info;
	mm_muxer_data *p_muxer_data;

	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_comp)->p_comp_private);
	if (p_muxer_data->muxer[0].state != MM_STATE_LOADED) {
		loge("comp is in %d, not in loaded.\n",
		     p_muxer_data->muxer[0].state);
		return MM_ERROR_INVALID_STATE;
	}
	if (port == MUX_PORT_AUDIO_INDEX) {
		p_port = &p_muxer_data->in_port_def[MUX_PORT_AUDIO_INDEX];
		p_bind_info = &p_muxer_data->in_port_bind[MUX_PORT_AUDIO_INDEX];
	} else if (port == MUX_PORT_VIDEO_INDEX) {
		p_port = &p_muxer_data->in_port_def[MUX_PORT_VIDEO_INDEX];
		p_bind_info = &p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX];
	} else {
		loge("component can not find port :%d\n", port);
		return MM_ERROR_BAD_PARAMETER;
	}

	// cancel setup tunnel
	if (NULL == h_bind_port && 0 == bind_port) {
		p_bind_info->flag = MM_FALSE;
		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_port;
		return MM_ERROR_NONE;
	}

	if (p_port->dir == MM_DIR_OUTPUT) {
		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_port;
		p_bind_info->flag = MM_TRUE;
	} else if (p_port->dir == MM_DIR_INPUT) {
		mm_param_port_def bind_port_param = {0};
		s32 ret;

		bind_port_param.port_index = bind_port;
		ret = mm_get_parameter(h_bind_port,
				       MM_INDEX_PARAM_PORT_DEFINITION,
				       &bind_port_param);
		if (ret != MM_ERROR_NONE) {
			loge("get bind port %u definition failed: %d\n",
			     bind_port, ret);
			return ret;
		}
		if (bind_port_param.dir != MM_DIR_OUTPUT) {
			loge("both ports are input.\n");
			return MM_ERROR_PORT_NOT_COMPATIBLE;
		}

		p_bind_info->bind_port_index = bind_port;
		p_bind_info->p_bind_comp = h_bind_port;
		p_bind_info->flag = MM_TRUE;
	} else {
		loge("port is neither output nor input.\n");
		return MM_ERROR_PORT_NOT_COMPATIBLE;
	}
	return error;
}

static s32 mm_muxer_set_callback(mm_handle h_component, mm_callback *p_callback,
				 void *p_app_data)
{
	s32 error = MM_ERROR_NONE;
	mm_muxer_data *p_muxer_data;
	p_muxer_data =
		(mm_muxer_data *)(((mm_component *)h_component)->p_comp_private);
	p_muxer_data->p_callback = p_callback;
	p_muxer_data->p_app_data = p_app_data;
	return error;
}

static void mm_muxer_show_debug_info(mm_muxer_data *p_muxer_data)
{
	if (!p_muxer_data->debug_en)
		return;

	printf("**************************Muxer comp info***************************\n");
	printf("\nVideo:  get_ok    get_fail    put_ok    put_fail    wr_ok    wr_fail\n");
	for (int i = 0; i < p_muxer_data->chn_num; i++) {
		printf("chn%2d: %6u    %8u    %6u    %8u    %5u    %7u\n", i,
			p_muxer_data->vpkt_info[i].get_ok_num,
			p_muxer_data->vpkt_info[i].get_fail_num,
			p_muxer_data->vpkt_info[i].put_ok_num,
			p_muxer_data->vpkt_info[i].put_fail_num,
			p_muxer_data->vpkt_info[i].write_ok_num,
			p_muxer_data->vpkt_info[i].write_fail_num);
	}
	printf("\nAudio:  get_ok    get_fail    put_ok    put_fail    wr_ok    wr_fail\n");
	for (int i = 0; i < p_muxer_data->audio_chn_num; i++) {
		printf("chn%2d: %6u    %8u    %6u    %8u    %5u    %7u\n", i,
			p_muxer_data->apkt_info[i].get_ok_num,
			p_muxer_data->apkt_info[i].get_fail_num,
			p_muxer_data->apkt_info[i].put_ok_num,
			p_muxer_data->apkt_info[i].put_fail_num,
			p_muxer_data->apkt_info[i].write_ok_num,
			p_muxer_data->apkt_info[i].write_fail_num);
	}
	printf("state: ");
	for (int i = 0; i < p_muxer_data->chn_num; i++) {
		printf("%s ",  mm_component_sta_to_str(p_muxer_data->muxer[i].state));
	}
	printf("\n");
}

void mm_muxer_show_perf_info(mm_muxer_data *p_muxer_data, u32 len, int chn)
{
	if (!p_muxer_data->debug_en)
		return;

	mm_muxer_perf_info *pf = &p_muxer_data->perf_info[chn];
	u64 time_diff = 0;

	pf->total_write_tm += (pf->tm_write_end - pf->tm_write_start);
	pf->total_cnt++;
	pf->total_bytes += len;
	if (pf->total_cnt >= 90) {
		time_diff = pf->tm_write_end - pf->last_write_tm;
		if (time_diff > 0) {
			printf("muxer video perf info:\n");
			printf("Chn    FPS    Bitrate(KB/S)    TotalTime(ms)    AvgSize    AvgWriteTime(ms)\n");
			printf("%3d    %3lu    %13lu    %13lu    %7lu    %16lu\n\n", chn,
			       pf->total_cnt * 1000 / time_diff,
			       pf->total_bytes / time_diff,
			       time_diff,
			       pf->total_bytes / pf->total_cnt,
			       pf->total_write_tm / pf->total_cnt);
		}
		pf->total_write_tm = 0;
		pf->total_cnt = 0;
		pf->total_bytes = 0;
		pf->last_write_tm = pf->tm_write_end;
	}
	if (pf->tm_write_end - pf->tm_write_start > 80)
		printf("muxer: write one frame size %u cost too much time %lu ms\n",
		       len, pf->tm_write_end - pf->tm_write_start);
}


static s32 create_muxer_thread(struct muxer_chn *p_muxer)
{
	char muxer_name[32] = {0};

	if (aic_msg_create(&p_muxer->msg) < 0) {
		loge("chn %d: aic_msg_create fail", p_muxer->chn_id);
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}
	p_muxer->create_msg = 1;

	if (pthread_mutex_init(&p_muxer->state_lock, NULL)) {
		loge("chn %d: state_lock init fail", p_muxer->chn_id);
		aic_msg_destroy(&p_muxer->msg);
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}
	p_muxer->create_lock = 1;

	snprintf(muxer_name, sizeof(muxer_name), "muxer%d", p_muxer->chn_id);
	p_muxer->thread_muxer = mpp_thread_create(muxer_name, 0, 0,
		mm_muxer_component_thread, p_muxer);
	if (!p_muxer->thread_muxer) {
		loge("mpp_thread_create muxer%d fail!\n",  p_muxer->chn_id);
		aic_msg_destroy(&p_muxer->msg);
		pthread_mutex_destroy(&p_muxer->state_lock);
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	return MM_ERROR_NONE;
}

static void create_init_thread(void *arg)
{
	mm_muxer_data *p_muxer_data = (mm_muxer_data *)arg;
	int i;

	/* wait for DEV_NUM to be set */
	mpp_sem_wait(p_muxer_data->sem_init, MPP_WAIT_FOREVER);

	logi("muxer init thread: chn_num=%d", p_muxer_data->chn_num);
	/* create msg, mutex, muxer object, and thread per channel */
	for (i = 0; i < p_muxer_data->chn_num; i++) {
		if (create_muxer_thread(&p_muxer_data->muxer[i]))
			loge("chn %d: create_muxer_thread fail", i);
	}
}

static s32 destroy_muxer_thread(struct muxer_chn *p_muxer)
{
	struct aic_message msg;

	pthread_mutex_lock(&p_muxer->state_lock);
	if (p_muxer->state != MM_STATE_LOADED) {
		logd("comp is in %d, not in loaded.\n", p_muxer->state);
		pthread_mutex_unlock(&p_muxer->state_lock);
		return MM_ERROR_INVALID_STATE;
	}
	pthread_mutex_unlock(&p_muxer->state_lock);

	msg.message_id = MM_COMMAND_STOP;
	msg.data_size = 0;
	aic_msg_put(&p_muxer->msg, &msg);
	mpp_thread_delete(p_muxer->thread_muxer);

	if (p_muxer->muxer_handle) {
		aic_muxer_destroy(p_muxer->muxer_handle);
		p_muxer->muxer_handle = NULL;
	}

	aic_msg_destroy(&p_muxer->msg);
	pthread_mutex_destroy(&p_muxer->state_lock);
	return MM_ERROR_NONE;
}

s32 mm_muxer_component_deinit(mm_handle h_component)
{
	mm_muxer_data *p_muxer_data;
	s32 error = MM_ERROR_NONE;
	mm_component *p_comp;
	s32 i;

	p_comp = (mm_component *)h_component;
	if (!p_comp || !p_comp->p_comp_private)
		return MM_ERROR_INVALID_STATE;

	p_muxer_data = (mm_muxer_data *)p_comp->p_comp_private;

	for (i = 0; i < p_muxer_data->chn_num; i++)
		destroy_muxer_thread(&p_muxer_data->muxer[i]);

	pthread_mutex_lock(&p_muxer_data->thread_init_lock);
	if (p_muxer_data->thread_init) {
		mpp_thread_delete(p_muxer_data->thread_init);
		p_muxer_data->thread_init = NULL;
	}
	pthread_mutex_unlock(&p_muxer_data->thread_init_lock);
	pthread_mutex_destroy(&p_muxer_data->thread_init_lock);

	if (p_muxer_data->sem_init)
		mpp_sem_delete(p_muxer_data->sem_init);
	pthread_mutex_destroy(&p_muxer_data->event_lock);
	mpp_free(p_muxer_data);
	p_muxer_data = NULL;
	return error;
}

s32 mm_muxer_component_init(mm_handle h_component)
{
	mm_param_port_def *p_audio_port, *p_video_port;
	mm_muxer_data *p_muxer_data;
	struct muxer_chn *p_muxer;
	s32 error = MM_ERROR_NONE;
	mm_component *p_comp;
	s32 i = 0;

	logd("mm_muxer_component_init....");

	p_comp = (mm_component *)h_component;

	p_muxer_data = (mm_muxer_data *)mpp_alloc(sizeof(mm_muxer_data));

	if (NULL == p_muxer_data) {
		loge("mpp_alloc(sizeof(MuxerDATATYPE) fail!\n");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	memset(p_muxer_data, 0x0, sizeof(mm_muxer_data));
	if (pthread_mutex_init(&p_muxer_data->thread_init_lock, NULL)) {
		loge("thread_init_lock init fail!\n");
		mpp_free(p_muxer_data);
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}
	p_comp->p_comp_private = (void *)p_muxer_data;
	p_muxer_data->h_self = p_comp;

	p_comp->set_callback = mm_muxer_set_callback;
	p_comp->send_command = mm_muxer_set_command;
	p_comp->get_state = mm_muxer_get_state;
	p_comp->get_parameter = mm_muxer_get_parameter;
	p_comp->set_parameter = mm_muxer_set_parameter;
	p_comp->get_config = mm_muxer_get_config;
	p_comp->set_config = mm_muxer_set_config;
	p_comp->bind_request = mm_muxer_bind_request;
	p_comp->deinit = mm_muxer_component_deinit;
	p_comp->send_buffer = NULL;
	p_comp->giveback_buffer = NULL;

	p_audio_port = &p_muxer_data->in_port_def[MUX_PORT_AUDIO_INDEX];
	p_video_port = &p_muxer_data->in_port_def[MUX_PORT_VIDEO_INDEX];

	p_audio_port->port_index = MUX_PORT_AUDIO_INDEX;
	p_audio_port->enable = MM_TRUE;
	p_audio_port->dir = MM_DIR_INPUT;

	p_video_port->port_index = MUX_PORT_VIDEO_INDEX;
	p_video_port->enable = MM_TRUE;
	p_video_port->dir = MM_DIR_INPUT;
	p_muxer_data->sem_init = mpp_sem_create();
	if (!p_muxer_data->sem_init) {
		loge("mpp_sem_create fail!\n");
		goto _EXIT;
	}
	for (i = 0; i < VENC_MAX_STRREAM_CHNS_NUM; i++) {
		p_muxer = &p_muxer_data->muxer[i];
		p_muxer->state = MM_STATE_LOADED;
		p_muxer->priv_data = p_muxer_data;
		p_muxer->chn_id = i;
		p_muxer->last_pkt_pts = -1;
	}
	/* create init thread — waits for DEV_NUM, then creates muxers */
	p_muxer_data->thread_init = mpp_thread_create("mux_init", 0, 0,
		create_init_thread, p_muxer_data);
	if (!p_muxer_data->thread_init) {
		loge("pthread_create init thread fail!\n");
		goto _EXIT;
	}
	if (pthread_mutex_init(&p_muxer_data->event_lock, NULL))
		goto _EXIT;

	return error;

_EXIT:
	for (i = 0; i < VENC_MAX_STRREAM_CHNS_NUM; i++) {
		p_muxer = &p_muxer_data->muxer[i];
		if (p_muxer->create_msg)
			aic_msg_destroy(&p_muxer->msg);
		if (p_muxer->create_lock)
			pthread_mutex_destroy(&p_muxer->state_lock);
	}
	if (p_muxer_data) {
		pthread_mutex_lock(&p_muxer_data->thread_init_lock);
		if (p_muxer_data->thread_init) {
			mpp_thread_delete(p_muxer_data->thread_init);
			p_muxer_data->thread_init = NULL;
		}
		pthread_mutex_unlock(&p_muxer_data->thread_init_lock);
		pthread_mutex_destroy(&p_muxer_data->thread_init_lock);
		if (p_muxer_data->sem_init)
			mpp_sem_delete(p_muxer_data->sem_init);
		mpp_free(p_muxer_data);
		p_muxer_data = NULL;
		p_comp->p_comp_private = NULL;
	}
	return error;
}


static void mm_muxer_event_notify(mm_muxer_data *p_muxer_data,
				  MM_EVENT_TYPE event, u32 data1, u32 data2,
				  void *p_event_data)
{
	if (p_muxer_data && p_muxer_data->p_callback &&
	    p_muxer_data->p_callback->event_handler) {
		pthread_mutex_lock(&p_muxer_data->event_lock);
		p_muxer_data->p_callback->event_handler(
			p_muxer_data->h_self, p_muxer_data->p_app_data, event,
			data1, data2, p_event_data);
		pthread_mutex_unlock(&p_muxer_data->event_lock);
	}
}

/* Flush the directory entry of 'file_path' to the medium. */
static int mm_muxer_sync_dir(const char *file_path)
{
	char dir[MUXER_TMP_PATH_SIZE];
	char *slash;
	int fd;

	snprintf(dir, sizeof(dir), "%s", file_path);
	slash = strrchr(dir, '/');
	if (!slash)
		return 0;
	if (slash == dir)
		slash[1] = '\0';
	else
		*slash = '\0';

	fd = open(dir, O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		loge("open dir %s failed: %s", dir, strerror(errno));
		return -1;
	}
	if (fsync(fd) != 0) {
		loge("fsync dir %s failed: %s", dir, strerror(errno));
		close(fd);
		return -1;
	}
	close(fd);
	return 0;
}

static void mm_muxer_close_current_file(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	int64_t file_size = 0;
	int64_t end_time;
	struct stat st;
	s32 trailer_ret;
	s32 close_ret;
	int renamed = 0;

	if (!p_muxer->muxer_handle)
		return;

	/* write moov, then flush the tail and fdatasync the file */
	trailer_ret = aic_muxer_write_trailer(p_muxer->muxer_handle);
	close_ret = aic_muxer_destroy(p_muxer->muxer_handle);
	p_muxer->muxer_handle = NULL;

	if (trailer_ret || close_ret) {
		loge("dev %d: finalize %s failed (trailer %d, close %d)",
		     p_muxer->chn_id, p_muxer->temp_file_path,
		     trailer_ret, close_ret);
		goto drop;
	}

	/* The data is already on the medium (destroy above does fdatasync).
	 * Only the final name needs to be made durable, so a single directory
	 * flush after the rename is enough: a power loss before it leaves at
	 * most a .tmp file, which storage init removes at next boot. */
	if (rename(p_muxer->temp_file_path, p_muxer->cur_file_path) != 0) {
		loge("dev %d: rename %s failed: %s", p_muxer->chn_id,
		     p_muxer->temp_file_path, strerror(errno));
		goto drop;
	}
	renamed = 1;

	if (mm_muxer_sync_dir(p_muxer->cur_file_path) != 0)
		goto drop;

	p_muxer->temp_file_path[0] = '\0';

	if (!p_muxer_data->storage || p_muxer->cur_file_path[0] == '\0')
		return;

	end_time = mpp_get_local_time();
	if (stat(p_muxer->cur_file_path, &st) == 0)
		file_size = st.st_size;

	aic_storage_record_file(p_muxer_data->storage,
				p_muxer->cur_file_path,
				p_muxer->chn_id,
				p_muxer->cur_start_time,
				end_time,
				(int)(end_time - p_muxer->cur_start_time),
				file_size, "");
	return;

drop:
	/* Any failed step: remove the segment and keep it out of the database */
	loge("dev %d: drop incomplete recording %s", p_muxer->chn_id,
	     renamed ? p_muxer->cur_file_path : p_muxer->temp_file_path);
	unlink(renamed ? p_muxer->cur_file_path : p_muxer->temp_file_path);
	p_muxer->temp_file_path[0] = '\0';
	p_muxer->cur_file_path[0] = '\0';
}

static s32 write_muxer_tail(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data;
	struct aic_muxer *muxer_handle;
	struct aic_av_packet av_pkt;
	struct mpp_packet vpkt;

	muxer_handle = p_muxer->muxer_handle;
	p_muxer_data = p_muxer->priv_data;

	if (!muxer_handle || !p_muxer_data) {
		loge("muxer_handle or muxer_data is null");
		return MM_ERROR_INSUFFICIENT_RESOURCES;
	}

	while (mm_muxer_get_vpacket(p_muxer_data, &vpkt, p_muxer->chn_id) == 0) {
		memset(&av_pkt, 0, sizeof(av_pkt));
		av_pkt.type = MPP_MEDIA_TYPE_VIDEO;
		av_pkt.data = vpkt.data;
		av_pkt.size = vpkt.size;
		av_pkt.pts = vpkt.pts > 0 ?
			vpkt.pts / 1000 : mpp_get_time_ms();
		av_pkt.flag = vpkt.flag;
		aic_muxer_write_packet(muxer_handle, &av_pkt);
		mm_muxer_put_vpacket(p_muxer_data, &vpkt, p_muxer->chn_id);
	}
	mm_muxer_close_current_file(p_muxer);

	return MM_ERROR_NONE;
}

/* split file only at key frame when duration exceeds segment length */
static s32 check_write_next_muxer(struct muxer_chn *p_muxer, s64 pts, u32 flag)
{
	s32 codec_type = p_muxer->media_info.video_stream.codec_type;
	if (codec_type == MPP_CODEC_VIDEO_ENCODER_H264) {
		if ((flag & PACKET_FLAG_KEY) &&
		    pts - p_muxer->last_pkt_pts > p_muxer->media_info.duration * 1000) {
			p_muxer->create_file_flag = 1;
			logd("create new file, flag 0x%x.", flag);
			return 1;
		}
	} else {
		if (pts - p_muxer->last_pkt_pts > p_muxer->media_info.duration * 1000) {
			p_muxer->create_file_flag = 1;
			logd("create new file.");
			return 0;
		}
	}

	return 0;
}

static void mm_muxer_state_change_to_invalid(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	pthread_mutex_lock(&p_muxer->state_lock);
	p_muxer->state = MM_STATE_INVALID;
	pthread_mutex_unlock(&p_muxer->state_lock);
	mm_muxer_event_notify(p_muxer_data, MM_EVENT_ERROR,
			      MM_ERROR_INVALID_STATE, 0, NULL);
	mm_muxer_event_notify(p_muxer_data, MM_EVENT_CMD_COMPLETE,
			      MM_COMMAND_STATE_SET, p_muxer->state, NULL);
}

static void mm_muxer_state_change_to_idle(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	if (MM_STATE_EXECUTING == p_muxer->state) {
		write_muxer_tail(p_muxer);
	} else if (MM_STATE_LOADED == p_muxer->state) {
		pthread_mutex_lock(&p_muxer_data->thread_init_lock);
		if (p_muxer_data->thread_init) {
			mpp_thread_delete(p_muxer_data->thread_init);
			p_muxer_data->thread_init = NULL;
		}
		pthread_mutex_unlock(&p_muxer_data->thread_init_lock);
	} else if (MM_STATE_PAUSE != p_muxer->state &&
		MM_STATE_LOADED != p_muxer->state) {
		loge("muxer%d in wrong state %d.\n", p_muxer->chn_id, p_muxer->state);
		goto fail;
	}
	pthread_mutex_lock(&p_muxer->state_lock);
	p_muxer->state = MM_STATE_IDLE;
	pthread_mutex_unlock(&p_muxer->state_lock);
	mm_muxer_event_notify(p_muxer_data, MM_EVENT_CMD_COMPLETE,
			      MM_COMMAND_STATE_SET, p_muxer->state, NULL);
	return;
fail:
	mm_muxer_event_notify(p_muxer_data, MM_EVENT_ERROR,
				MM_ERROR_INCORRECT_STATE_TRANSITION,
				p_muxer->state, NULL);
}

static void mm_muxer_state_change_to_loaded(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	if (MM_STATE_IDLE == p_muxer->state) {
		pthread_mutex_lock(&p_muxer->state_lock);
		p_muxer->state = MM_STATE_LOADED;
		pthread_mutex_unlock(&p_muxer->state_lock);
		mm_muxer_event_notify(p_muxer_data, MM_EVENT_CMD_COMPLETE,
			      MM_COMMAND_STATE_SET, p_muxer->state, NULL);
	} else {
		mm_muxer_event_notify(p_muxer_data, MM_EVENT_ERROR,
				      MM_ERROR_INCORRECT_STATE_TRANSITION,
				      p_muxer->state, NULL);
		loge("muxer%d in wrong state %d.\n", p_muxer->chn_id, p_muxer->state);
	}
}

static void mm_muxer_state_change_to_executing(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	if (MM_STATE_IDLE != p_muxer->state &&
	    MM_STATE_PAUSE != p_muxer->state) {
		mm_muxer_event_notify(p_muxer_data, MM_EVENT_ERROR,
				      MM_ERROR_INCORRECT_STATE_TRANSITION,
				      p_muxer->state, NULL);
		loge("muxer%d in wrong state %d.\n", p_muxer->chn_id, p_muxer->state);
		return;
	}
	pthread_mutex_lock(&p_muxer->state_lock);
	p_muxer->state = MM_STATE_EXECUTING;
	pthread_mutex_unlock(&p_muxer->state_lock);
}

static void mm_muxer_state_change_to_pause(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	if (MM_STATE_EXECUTING != p_muxer->state) {
		mm_muxer_event_notify(p_muxer_data, MM_EVENT_ERROR,
				      MM_ERROR_INCORRECT_STATE_TRANSITION,
				      p_muxer->state, NULL);
		loge("muxer%d in wrong state %d.\n", p_muxer->chn_id, p_muxer->state);
		return;
	}

	pthread_mutex_lock(&p_muxer->state_lock);
	p_muxer->state = MM_STATE_PAUSE;
	pthread_mutex_unlock(&p_muxer->state_lock);
}

static int mm_muxer_component_process_cmd(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	s32 cmd = MM_COMMAND_UNKNOWN;
	struct aic_message message;
	s32 cmd_data;

	if (aic_msg_get(&p_muxer->msg, &message) == 0) {
		cmd = message.message_id;
		cmd_data = message.param;
		logi("cmd:%d, cmd_data:%d\n", cmd, cmd_data);
		if (MM_COMMAND_STATE_SET == cmd) {
			pthread_mutex_lock(&p_muxer->state_lock);
			if (p_muxer->state == (MM_STATE_TYPE)(cmd_data)) {
				pthread_mutex_unlock(&p_muxer->state_lock);
				mm_muxer_event_notify(p_muxer_data,
						      MM_EVENT_ERROR,
						      MM_ERROR_SAME_STATE, 0,
						      NULL);
				goto CMD_EXIT;
			}
			pthread_mutex_unlock(&p_muxer->state_lock);
			switch ((MM_STATE_TYPE)(cmd_data)) {
			case MM_STATE_INVALID:
				mm_muxer_state_change_to_invalid(p_muxer);
				break;
			case MM_STATE_LOADED:
				mm_muxer_state_change_to_loaded(p_muxer);
				break;
			case MM_STATE_IDLE:
				mm_muxer_state_change_to_idle(p_muxer);
				break;
			case MM_STATE_EXECUTING:
				mm_muxer_state_change_to_executing(p_muxer);
				break;
			case MM_STATE_PAUSE:
				mm_muxer_state_change_to_pause(p_muxer);
				break;
			default:
				break;
			}
		} else if (MM_COMMAND_STOP == cmd) {
			logi("mm_muxer_component_thread ready to exit!!!\n");
			goto CMD_EXIT;
		}
	}

CMD_EXIT:
	return cmd;
}

static int aic_muxer_create_new_file(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = p_muxer->priv_data;
	s32 ret = MM_ERROR_NONE;
	struct timespec ts;
	struct tm local_tm;
	int ms, tries, found;

	if (!p_muxer || !p_muxer->priv_data) {
		loge("muxer or priva data is null.");
		return -1;
	}
	if (strlen((char *)p_muxer->path) <= 0) {
		loge("dev %d: user not set output path.", p_muxer->chn_id);
		return -1;
	}

	/* close current file and record to storage */
	mm_muxer_close_current_file(p_muxer);

	clock_gettime(CLOCK_REALTIME, &ts);
	localtime_r(&ts.tv_sec, &local_tm);
	ms = (int)(ts.tv_nsec / 1000000);

	/* Millisecond suffix; if the RTC is frozen and a previous session used
	 * this millisecond, bump it until a free name is found.  In practice the
	 * first candidate is free; a small bound is enough, and when it is
	 * exhausted we refuse to create rather than overwrite an old file. */
	found = 0;
	for (tries = 0; tries < 10; tries++) {
		int msf = (ms + tries) % 1000;

		if (p_muxer_data->chn_num > 1)
			snprintf(p_muxer->cur_file_path,
				 sizeof(p_muxer->cur_file_path),
				 "%s/%04d%02d%02d_%02d%02d%02d_%03d_%d.mp4",
				 p_muxer->path,
				 1900 + local_tm.tm_year, 1 + local_tm.tm_mon,
				 local_tm.tm_mday, local_tm.tm_hour,
				 local_tm.tm_min, local_tm.tm_sec,
				 msf, p_muxer->chn_id);
		else
			snprintf(p_muxer->cur_file_path,
				 sizeof(p_muxer->cur_file_path),
				 "%s/%04d%02d%02d_%02d%02d%02d_%03d.mp4",
				 p_muxer->path,
				 1900 + local_tm.tm_year, 1 + local_tm.tm_mon,
				 local_tm.tm_mday, local_tm.tm_hour,
				 local_tm.tm_min, local_tm.tm_sec, msf);

		if (access(p_muxer->cur_file_path, F_OK) != 0) {
			found = 1;
			break;
		}
	}
	if (!found) {
		loge("dev %d: no free file name at %02d:%02d:%02d",
		     p_muxer->chn_id, local_tm.tm_hour, local_tm.tm_min,
		     local_tm.tm_sec);
		return -1;
	}

	snprintf(p_muxer->temp_file_path, sizeof(p_muxer->temp_file_path),
		 "%s.tmp", p_muxer->cur_file_path);

	p_muxer->cur_start_time = mpp_get_local_time();
	printf("dev %d recorder file:%s\n", p_muxer->chn_id,
	       p_muxer->cur_file_path);
	ret = aic_muxer_create((unsigned char *)p_muxer->temp_file_path,
			       &p_muxer->muxer_handle, p_muxer_data->muxer_type);
	if (ret != 0 || !p_muxer->muxer_handle) {
		loge("dev %d: create %s failed (%d).", p_muxer->chn_id,
		     p_muxer->temp_file_path, ret);
		p_muxer->muxer_handle = NULL;
		return -1;
	}
	p_muxer->media_info.duration = p_muxer->max_duration;
	ret = aic_muxer_init(p_muxer->muxer_handle, &p_muxer->media_info);
	if (ret != 0) {
		loge("aic_muxer_init error %d.", ret);
		goto failed;
	}
	ret = aic_muxer_write_header(p_muxer->muxer_handle);
	if (ret != 0) {
		loge("aic_muxer_write_header error %d.", ret);
		goto failed;
	}

	return 0;

failed:
	aic_muxer_destroy(p_muxer->muxer_handle);
	p_muxer->muxer_handle = NULL;
	unlink(p_muxer->temp_file_path);
	return ret;
}

static int mm_snapshot_get_pkt(struct muxer_chn *p_muxer, struct mpp_packet *vpkt, int chn_id)
{
	mm_muxer_data *p_muxer_data = (mm_muxer_data *)p_muxer->priv_data;
	mm_component *h_venc_comp = NULL;
	mm_buffer buffer = {0};

	h_venc_comp = p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX].p_bind_comp;
	if (!h_venc_comp)
		return MM_ERROR_NULL_POINTER;

	buffer.type = MM_BUFFER_DATA_PACKET;
	buffer.size = sizeof(mm_packet);
	buffer.packet.dev_id = chn_id;
	buffer.packet.stream_type = MM_STREAM_TYPE_JPEG;

	if (mm_get_buffer(h_venc_comp, &buffer)) {
		return MM_ERROR_EMPTY_DATA;
	}

	memcpy(vpkt, &buffer.packet.mpp_packet, sizeof(struct mpp_packet));

	return MM_ERROR_NONE;
}

static int mm_snapshot_put_pkt(struct muxer_chn *p_muxer, struct mpp_packet *vpkt, int chn_id)
{
	mm_muxer_data *p_muxer_data = (mm_muxer_data *)p_muxer->priv_data;
	mm_component *h_venc_comp = NULL;
	mm_buffer buffer = {0};

	h_venc_comp = p_muxer_data->in_port_bind[MUX_PORT_VIDEO_INDEX].p_bind_comp;
	if (!h_venc_comp)
		return MM_ERROR_NULL_POINTER;

	buffer.type = MM_BUFFER_DATA_PACKET;
	buffer.size = sizeof(mm_packet);
	buffer.packet.dev_id = chn_id;
	buffer.packet.stream_type = MM_STREAM_TYPE_JPEG;

	memcpy(&buffer.packet.mpp_packet, vpkt, sizeof(struct mpp_packet));
	if (mm_put_buffer(h_venc_comp, &buffer)) {
		return MM_ERROR_EMPTY_DATA;
	}

	return MM_ERROR_NONE;
}

static int mm_snapshot_write(mm_muxer_data *p_muxer_data, struct mpp_packet *vpkt, int chn_id)
{
	struct muxer_chn *p_muxer = &p_muxer_data->muxer[chn_id];
	char *file_path = NULL;
	struct tm local_tm;
	int file_size = 0;
	FILE *fp = NULL;

	if (strlen((char *)p_muxer->path) <= 0) {
		loge("user not set output path.");
		return MM_ERROR_EMPTY_DATA;
	}
	file_size = MUXER_MAX_PATH_SIZE;
	file_path = mpp_alloc(file_size);
	if (!file_path) {
		loge("malloc file path for snapshot failed.");
		return MM_ERROR_NULL_POINTER;
	}
	mpp_get_local_tm(&local_tm);
	memset(file_path, 0, file_size);
	if (p_muxer_data->chn_num > 1)
		snprintf(file_path, file_size,
			 "%s/%04d%02d%02d_%02d%02d%02d_%d.jpg", p_muxer->path,
			 1900 + local_tm.tm_year, 1 + local_tm.tm_mon, local_tm.tm_mday,
			 local_tm.tm_hour, local_tm.tm_min, local_tm.tm_sec, chn_id);
	else
		snprintf(file_path, file_size,
		 "%s/%04d%02d%02d_%02d%02d%02d.jpg", p_muxer->path,
		 1900 + local_tm.tm_year, 1 + local_tm.tm_mon, local_tm.tm_mday,
		 local_tm.tm_hour, local_tm.tm_min, local_tm.tm_sec);

	printf("dev %d snapshot file:%s\n", chn_id, file_path);

	fp = fopen(file_path, "wb");
	if (fp == NULL) {
		loge("fopen %s error\n", file_path);
		mpp_free(file_path);
		return MM_ERROR_NULL_POINTER;
	}
	fwrite(vpkt->data, 1, vpkt->size, fp);
	fflush(fp);
	fclose(fp);
	p_muxer->snapshot_en = MM_FALSE;

	if (p_muxer_data->storage) {
		aic_storage_record_picture(p_muxer_data->storage,
					  file_path, chn_id,
					  (int64_t)mpp_get_local_time(),
					  vpkt->size);
	}

	mpp_free(file_path);
	return MM_ERROR_NONE;
}

static int mm_muxer_snapshot(mm_muxer_data *p_muxer_data, struct mpp_packet *vpkt, int chn_id)
{
	struct muxer_chn *p_muxer = &p_muxer_data->muxer[chn_id];
	struct mpp_packet *fpkt = NULL;
	struct mpp_packet jpkt = {0};
	int ret = MM_ERROR_NONE;
	int codec_type;

	if (!p_muxer_data || !vpkt)
		return -1;

	if (MM_FALSE == p_muxer->snapshot_en)
		return 0;

	codec_type = p_muxer->media_info.video_stream.codec_type;
	if (MPP_CODEC_VIDEO_ENCODER_H264 == codec_type) {
		ret = mm_snapshot_get_pkt(p_muxer, &jpkt, chn_id);
		if (ret != MM_ERROR_NONE)
			return 0;
		fpkt = &jpkt;
	} else {
		/* recoder stream is MJPEG, direct use vpkt*/
		fpkt = vpkt;
	}

	ret = mm_snapshot_write(p_muxer_data, fpkt, chn_id);
	if (ret != MM_ERROR_NONE)
		loge("write snapshot failed, chn_id %d.", chn_id);
	p_muxer->snapshot_en = MM_FALSE;

	if (MPP_CODEC_VIDEO_ENCODER_H264 == codec_type)
		mm_snapshot_put_pkt(p_muxer, fpkt, chn_id);

	return ret;
}


static s32 mm_muxer_process_vpkt(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = (mm_muxer_data *)p_muxer->priv_data;
	int chn = p_muxer->chn_id;
	struct aic_av_packet av_pkt;
	struct mpp_packet vpkt;
	s32 ret = MM_ERROR_NONE;

	if (!p_muxer->muxer_handle)
		return -1;

	/*1. get encoded packet from encoder*/
	ret = mm_muxer_get_vpacket(p_muxer_data, &vpkt, chn);
	if (ret == ENC_NO_READY_PACKET) {
		return -1;
	} else if (ret < 0) {
		logd("get video packet failed %d.", ret);
		return -1;
	}
	mm_muxer_snapshot(p_muxer_data, &vpkt, chn);

	/*2. convert mpp_packet to aic_av_packet*/
	memset(&av_pkt, 0, sizeof(av_pkt));
	av_pkt.data = vpkt.data;
	av_pkt.size = vpkt.size;
	av_pkt.pts = vpkt.pts > 0 ? vpkt.pts / 1000 : mpp_get_time_ms();
	av_pkt.flag = vpkt.flag;
	av_pkt.type = MPP_MEDIA_TYPE_VIDEO;

	/*3. duration tracking for file splitting*/
	if (p_muxer->last_pkt_pts <= 0)
		p_muxer->last_pkt_pts = av_pkt.pts;

	logd("avpkt: size: %d, pts: %ld, last_pts: %ld, flag:%x.",
		av_pkt.size, av_pkt.pts, p_muxer->last_pkt_pts, av_pkt.flag);
	if (check_write_next_muxer(p_muxer, av_pkt.pts, av_pkt.flag)) {
		/* split immediately: the current key frame must start the
		 * new file, otherwise the new file begins with a P frame
		 * and cannot be decoded independently */
		if (aic_muxer_create_new_file(p_muxer) == 0) {
			p_muxer->create_file_flag = 0;
			p_muxer->last_pkt_pts = av_pkt.pts;
		}
	}

	if (!p_muxer->muxer_handle) {
		mm_muxer_put_vpacket(p_muxer_data, &vpkt, chn);
		return -1;
	}

	/*4. write packet to muxer*/
	p_muxer_data->perf_info[chn].tm_write_start = mpp_get_time_ms();
	ret = aic_muxer_write_packet(p_muxer->muxer_handle, &av_pkt);
	if (ret == 0) {
		p_muxer_data->vpkt_info[chn].write_ok_num++;
		p_muxer_data->perf_info[chn].tm_write_end = mpp_get_time_ms();
		mm_muxer_show_perf_info(p_muxer_data, av_pkt.size, chn);
	} else if (ret == -2) { // AIC_NO_SPACE
		p_muxer_data->vpkt_info[chn].write_fail_num++;
		loge("AIC_NO_SPACE\n");
	} else {
		p_muxer_data->vpkt_info[chn].write_fail_num++;
		loge("other error\n");
	}

	/*4. put packet to encoder*/
	mm_muxer_put_vpacket(p_muxer_data, &vpkt, chn);

	return MM_ERROR_NONE;
}

static s32 mm_muxer_get_apacket(mm_muxer_data *p_muxer_data,
				struct mpp_packet **pkt, int chn_id)
{
	struct aic_audio_encoder *encoder = NULL;
	mm_component *h_aenc_comp = NULL;
	mm_param_handle enc_handle;

	h_aenc_comp =
		p_muxer_data->in_port_bind[MUX_PORT_AUDIO_INDEX].p_bind_comp;
	if (h_aenc_comp == NULL) {
		logd("get h_aenc_comp is null");
		return -MM_ERROR_NULL_POINTER;
	}
	enc_handle.id = chn_id;
	enc_handle.handle = NULL;
	mm_get_parameter(h_aenc_comp, MM_INDEX_PARAM_AUDIO_ENCODER_HANDLE, (void *)&enc_handle);
	if (enc_handle.handle == NULL) {
		logd("get audio encoder is null");
		return -MM_ERROR_NULL_POINTER;
	}
	encoder = (struct aic_audio_encoder *)enc_handle.handle;
	*pkt = aic_audio_encoder_get_es_package(encoder);
	if (*pkt == NULL) {
		p_muxer_data->apkt_info[chn_id].get_fail_num++;
		return -1;
	}

	p_muxer_data->apkt_info[chn_id].get_ok_num++;
	return 0;
}

static s32 mm_muxer_put_apacket(mm_muxer_data *p_muxer_data,
				struct mpp_packet *pkt, int chn_id)
{
	struct aic_audio_encoder *encoder = NULL;
	mm_component *h_aenc_comp = NULL;
	mm_param_handle enc_handle;

	if (pkt == NULL)
		return -1;

	h_aenc_comp =
		p_muxer_data->in_port_bind[MUX_PORT_AUDIO_INDEX].p_bind_comp;
	if (h_aenc_comp == NULL)
		return -MM_ERROR_NULL_POINTER;

	enc_handle.id = chn_id;
	enc_handle.handle = NULL;
	mm_get_parameter(h_aenc_comp, MM_INDEX_PARAM_AUDIO_ENCODER_HANDLE, (void *)&enc_handle);
	if (enc_handle.handle == NULL) {
		logd("get audio encoder is null");
		return -MM_ERROR_NULL_POINTER;
	}
	encoder = (struct aic_audio_encoder *)enc_handle.handle;
	if (aic_audio_encoder_back_es_packet(encoder, pkt)) {
		p_muxer_data->apkt_info[chn_id].put_fail_num++;
		return -1;
	}

	p_muxer_data->apkt_info[chn_id].put_ok_num++;
	return 0;
}

static s32 mm_muxer_process_apkt(struct muxer_chn *p_muxer)
{
	mm_muxer_data *p_muxer_data = (mm_muxer_data *)p_muxer->priv_data;
	struct mpp_packet *apkt = NULL;
	int chn = p_muxer->chn_id;

	struct aic_av_packet av_pkt;
	s32 ret = MM_ERROR_NONE;

	if (!p_muxer->muxer_handle)
		return -1;
	if (chn < 0 || chn >= p_muxer_data->audio_chn_num)
		return -1;

	/* 1. get encoded audio packet from encoder */
	ret = mm_muxer_get_apacket(p_muxer_data, &apkt, chn);
	if (ret < 0 || apkt == NULL)
		return -1;

	/* 2. convert to aic_av_packet */
	memset(&av_pkt, 0, sizeof(av_pkt));
	av_pkt.data = apkt->data;
	av_pkt.size = apkt->size;
	av_pkt.type = MPP_MEDIA_TYPE_AUDIO;
	av_pkt.stream_index = 1;
	av_pkt.pts = apkt->pts > 0 ? apkt->pts / 1000 : mpp_get_time_ms();

	/* 3. write to muxer (audio always to chn 0) */
	ret = aic_muxer_write_packet(p_muxer->muxer_handle, &av_pkt);
	if (ret == 0)
		p_muxer_data->apkt_info[chn].write_ok_num++;
	else
		p_muxer_data->apkt_info[chn].write_fail_num++;

	/* 4. return packet to encoder */
	mm_muxer_put_apacket(p_muxer_data, apkt, chn);

	return ret;
}

static void mm_muxer_component_thread(void *p_thread_data)
{
	struct muxer_chn *p_muxer = (struct muxer_chn *)p_thread_data;
	s32 cmd = MM_COMMAND_UNKNOWN;
	s32 ret = MM_ERROR_NONE;

	if (!p_muxer || !p_muxer->priv_data) {
		loge("p_muxer or p_muxer->priv_data is null");
		return;
	}
	p_muxer->create_file_flag = 1;

	while (1) {
		/* process cmd and change state */
		cmd = mm_muxer_component_process_cmd(p_muxer);
		if (MM_COMMAND_STATE_SET == cmd) {
			continue;
		} else if (MM_COMMAND_STOP == cmd) {
			goto _EXIT;
		}

		if (p_muxer->state != MM_STATE_EXECUTING) {
			aic_msg_wait_new_msg(&p_muxer->msg, 0);
			continue;
		}

		// process data
		if (p_muxer->create_file_flag) {
			aic_muxer_create_new_file(p_muxer);
			p_muxer->create_file_flag = 0;
			p_muxer->last_pkt_pts = -1;
		}

		ret = mm_muxer_process_vpkt(p_muxer);
		ret |= mm_muxer_process_apkt(p_muxer);

		if (ret)
			aic_msg_wait_new_msg(&p_muxer->msg, 5000);
	}
_EXIT:
	return;
}
