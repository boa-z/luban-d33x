/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_audio_render
 */
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <linux/fb.h>
#include <video/artinchip_fb.h>
#include <sys/ioctl.h>
#include <alsa/asoundlib.h>

#include "mpp_mem.h"
#include "mpp_log.h"
#include "aic_audio_render.h"

/* dev_id and dev_soun map
now only one dev
  0 -----DEV_SOUND_DEFAULT
*/

/*change from "default" to "plug:dmix" for support multitrack mix*/
#define DEV_SOUND_DEFAULT "plug:dmix"

#define AIC_AUDIO_STATUS_PLAY 0
#define AIC_AUDIO_STATUS_PAUSE 1
#define AIC_AUDIO_STATUS_STOP 2

struct aic_alsa_audio_render{
	struct aic_audio_render base;
	struct aic_audio_render_attr attr;
	snd_pcm_t      *alsa_handle;
	snd_pcm_hw_params_t *alse_hw_param;
	snd_mixer_t *alsa_mixer_handle;
	snd_mixer_elem_t *alsa_mixer_elem;
	long vol;
	int status;
};

s32 asla_volum_init(struct aic_audio_render *render, const char *track_name)
{
	snd_mixer_t *handle;
	snd_mixer_selem_id_t *sid;
	snd_mixer_elem_t *elem;
	const char *card = "default";
	const char *selem_name = (NULL == track_name) ? "AUDIO" : track_name;
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	long vol = 0;
	if (!alsa_render) {
		loge("param error!!!\n");
		return -1;
	}

	if (snd_mixer_open(&handle, 0) < 0 || !handle) {
		loge("snd_mixer_open error!!!\n");
		return -1;
	}
	snd_mixer_attach(handle, card);
	snd_mixer_selem_register(handle, NULL, NULL);
	snd_mixer_load(handle);

	snd_mixer_selem_id_alloca(&sid);
	snd_mixer_selem_id_set_index(sid, 0);
	snd_mixer_selem_id_set_name(sid, selem_name);
	elem = snd_mixer_find_selem(handle, sid);
	if (!elem) {
		loge("Can't find volume elem\n");
		snd_mixer_close(handle);
		alsa_render->alsa_mixer_handle = NULL;
		return -1;
	}

	snd_mixer_selem_get_playback_volume(elem,0,&vol);
	logd("vol:[%ld]\n",vol);
	alsa_render->vol = vol;
	alsa_render->alsa_mixer_handle = handle;
	alsa_render->alsa_mixer_elem = elem;

	return 0;
}

s32 alsa_audio_render_init(struct aic_audio_render *render,s32 dev_id)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	char device_name[64] = {0};
	char track_name[32] = {0};

	if (render == NULL) {
		loge("param error!!!\n");
		return -1;
	}

	if (0 <= dev_id && dev_id <= 7) {
		snprintf(track_name, sizeof(track_name), "track%d", dev_id);
		snprintf(device_name, sizeof(device_name), "plug:%s", track_name);
	} else {
		snprintf(device_name, sizeof(device_name), "%s", DEV_SOUND_DEFAULT);
		snprintf(track_name, sizeof(track_name), "AUDIO");
	}

	if (snd_pcm_open(&alsa_render->alsa_handle, device_name, SND_PCM_STREAM_PLAYBACK, 0) < 0) {
		loge("snd_pcm_open failed!!!\n");
		return -1;
	}

	if (asla_volum_init(render, track_name) != 0) {
		snd_pcm_close(alsa_render->alsa_handle);
		alsa_render->alsa_handle = NULL;
		loge("asla_volum_init error\n");
		return -1;
	}

	alsa_render->status = AIC_AUDIO_STATUS_PLAY;

	return 0;
}

s32 alsa_audio_render_destroy(struct aic_audio_render *render)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;

	if (render == NULL) {
		loge("param error!!!\n");
		return -1;
	}
	if (alsa_render->alsa_handle) {
		if (snd_pcm_drain(alsa_render->alsa_handle) < 0) {
			logw("snd_pcm_drain failed");
		}
		if (snd_pcm_close(alsa_render->alsa_handle) < 0) {
			logw("snd_pcm_close failed");
		}
		alsa_render->alsa_handle = NULL;
	}

	if (alsa_render->alsa_mixer_handle) {
		snd_mixer_close(alsa_render->alsa_mixer_handle);
		alsa_render->alsa_mixer_handle = NULL;
	}

	if (alsa_render->alse_hw_param) {
        snd_pcm_hw_params_free(alsa_render->alse_hw_param);
        alsa_render->alse_hw_param = NULL;
    }

	mpp_free(alsa_render);
	return 0;
}

s32 alsa_audio_render_set_attr(struct aic_audio_render *render,struct aic_audio_render_attr *attr)
{
	u32 rate;
	snd_pcm_uframes_t period_size = 32*1024;
	snd_pcm_hw_params_t *alse_hw_param;

	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	if (render == NULL || attr == NULL) {
		loge("param error!!!\n");
		return -1;
	}
	if (!alsa_render->alsa_handle) {
		loge("alsa_handle is NULL, call init first\n");
		return -1;
	}
	alsa_render->attr.bits_per_sample = attr->bits_per_sample;
	alsa_render->attr.channels = attr->channels;
	alsa_render->attr.sample_rate = attr->sample_rate;
	alsa_render->attr.smples_per_frame = attr->smples_per_frame;
	logd("bits_per_sample:%d,"\
		 "channels:%d,"\
		 "sample_rate:%d,"\
		 "smples_per_frame:%d\n"\
		 ,alsa_render->attr.bits_per_sample
		 ,alsa_render->attr.channels
		 ,alsa_render->attr.sample_rate
		 ,alsa_render->attr.smples_per_frame);

	if (!alsa_render->alse_hw_param) {
		if (snd_pcm_hw_params_malloc(&alse_hw_param) < 0) {
			loge("snd_pcm_hw_params_malloc failed");
			return -1;
		}
		alsa_render->alse_hw_param = alse_hw_param;
		logd("snd_pcm_hw_params_malloc\n");
	} else {
		return 0;
	}

	if (snd_pcm_hw_params_any(alsa_render->alsa_handle, alsa_render->alse_hw_param) < 0) {
		loge("snd_pcm_hw_params_any failed!!!\n");
		goto hw_params_err;
	}

	if (snd_pcm_hw_params_set_access(alsa_render->alsa_handle, alsa_render->alse_hw_param,SND_PCM_ACCESS_RW_INTERLEAVED) < 0) {
		loge("snd_pcm_hw_params_set_access failed!!!\n");
		goto hw_params_err;
	}

	if (snd_pcm_hw_params_set_format(alsa_render->alsa_handle, alsa_render->alse_hw_param, SND_PCM_FORMAT_S16_LE) < 0) {
		loge("snd_pcm_hw_params_set_format failed!!!\n");
		goto hw_params_err;
	}

	if (snd_pcm_hw_params_set_channels(alsa_render->alsa_handle, alsa_render->alse_hw_param, alsa_render->attr.channels) < 0) {
		loge("snd_pcm_hw_params_set_channels %d failed!!!\n", alsa_render->attr.channels);
		goto hw_params_err;
	}
	rate = alsa_render->attr.sample_rate;
	if (snd_pcm_hw_params_set_rate_near(alsa_render->alsa_handle, alsa_render->alse_hw_param, &rate, 0) < 0) {
		loge("snd_pcm_hw_params_set_rate_near failed!!!\n");
		goto hw_params_err;
	}
	if ((float)alsa_render->attr.sample_rate * 1.05 < rate || (float)alsa_render->attr.sample_rate * 0.95 > rate) {
		logw("rate is not accurate(request: %d, got: %d)", alsa_render->attr.sample_rate, rate);
	}

	period_size = alsa_render->attr.smples_per_frame;

	if (snd_pcm_hw_params_set_period_size_near(alsa_render->alsa_handle, alsa_render->alse_hw_param, &period_size, 0) < 0) {
		loge("snd_pcm_hw_params_set_period_size_near failed!!!\n");
		goto hw_params_err;
	}

	period_size = 4*period_size;

	if (snd_pcm_hw_params_set_buffer_size_near(alsa_render->alsa_handle, alsa_render->alse_hw_param, &period_size) < 0) {
		loge("snd_pcm_hw_params_set_period_size_near failed!!!\n");
		goto hw_params_err;
	}

	if (snd_pcm_hw_params(alsa_render->alsa_handle, alsa_render->alse_hw_param) < 0) {
		loge("Unable to install hw params:");
		goto hw_params_err;
	}

	return 0;

hw_params_err:
	snd_pcm_hw_params_free(alsa_render->alse_hw_param);
	alsa_render->alse_hw_param = NULL;
	return -1;
}

s32 alsa_audio_render_get_attr(struct aic_audio_render *render,struct aic_audio_render_attr *attr)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	if (render == NULL || attr == NULL) {
		loge("param error!!!\n");
		return -1;
	}
	attr->bits_per_sample = alsa_render->attr.bits_per_sample;
	attr->channels = alsa_render->attr.channels;
	attr->sample_rate = alsa_render->attr.sample_rate;
	attr->smples_per_frame = alsa_render->attr.smples_per_frame;
	logd("bits_per_sample:%d,"\
		 "channels:%d,"\
		 "sample_rate:%d,"\
		 "smples_per_frame:%d\n"\
		 ,attr->bits_per_sample
		 ,attr->channels
		 ,attr->sample_rate
		 ,attr->smples_per_frame);
	return 0;
}

s32 alsa_audio_render_rend(struct aic_audio_render *render, void* pData, s32 nDataSize)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	s32 ret = 0;
	s32 count = 0;
	s32 pos = 0;

	if (alsa_render == NULL || pData == NULL || nDataSize == 0) {
		loge("param error!!!\n");
		return -1;
	}
	if (!alsa_render->alsa_handle) {
		loge("alsa_handle is NULL\n");
		return -1;
	}
	count = nDataSize/(alsa_render->attr.channels*alsa_render->attr.bits_per_sample/8);
	while(count > 0) {
		ret = snd_pcm_writei(alsa_render->alsa_handle, pData+pos, count);
		if (ret == -EAGAIN) {
			snd_pcm_wait(alsa_render->alsa_handle, 100);
			continue;
		} else if (ret == -EPIPE) {
			if (snd_pcm_prepare(alsa_render->alsa_handle) < 0)
				loge("Can't recovery from underrun, prepare failed: %s\n", snd_strerror(ret));
			continue;
		} else if (ret == -ESTRPIPE) {
			while ((ret = snd_pcm_resume(alsa_render->alsa_handle)) == -EAGAIN)
				usleep(1000);
			if (ret < 0) {
				loge("snd_pcm_resume error, ret: %d", ret);
				return -1;
			}
			continue;
		} else if (ret < 0) {
			loge("write error, ret: %d", ret);
			return -1;
		}
		count -= ret;
		pos += ret * alsa_render->attr.channels * alsa_render->attr.bits_per_sample / 8;
	}
	return 0;

}

s64 alsa_audio_render_get_cached_time(struct aic_audio_render *render)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	snd_pcm_sframes_t delayp;
	s64 delay_us;
	if (!alsa_render->alsa_handle) {
		logd("alsa_handle is NULL, cached_time=0");
		return 0;
	}
	s32 ret = snd_pcm_delay(alsa_render->alsa_handle,&delayp);
	if (ret == 0) {
		delay_us = (s64)(((float) delayp * 1000000)/alsa_render->attr.sample_rate);
	} else {
		delay_us = 0;
	}
	return delay_us;
}

/* Set the playback state; returns 0 when it is already the requested one. */
static s32 alsa_audio_render_set_pause(struct aic_audio_render *render, int pause)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	int status = pause ? AIC_AUDIO_STATUS_PAUSE : AIC_AUDIO_STATUS_PLAY;
	int ret;

	if (alsa_render->status == status)
		return 0;

	if (alsa_render->status != (pause ? AIC_AUDIO_STATUS_PLAY
					  : AIC_AUDIO_STATUS_PAUSE)) {
		loge("invalid state %d\n", alsa_render->status);
		return -1;
	}

	if (pause && alsa_render->alse_hw_param)
		logd("AIC_AUDIO_STATUS_PLAY,can_pause:%d\n",
		     snd_pcm_hw_params_can_pause(alsa_render->alse_hw_param));

	ret = snd_pcm_pause(alsa_render->alsa_handle, pause);
	if (ret == 0) {
		alsa_render->status = status;
		logd("enter %s\n", pause ? "AIC_AUDIO_STATUS_PAUSE"
					 : "AIC_AUDIO_STATUS_PLAY");
	}
	return ret;
}

s32 alsa_audio_render_pause(struct aic_audio_render *render)
{
	return alsa_audio_render_set_pause(render, 1);
}

s32 alsa_audio_render_resume(struct aic_audio_render *render)
{
	return alsa_audio_render_set_pause(render, 0);
}

s32 alsa_audio_render_get_volume(struct aic_audio_render *render)
{
	long min, max;
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	if (!alsa_render->alsa_mixer_elem) {
		return -1;
	}
	snd_mixer_selem_get_playback_volume_range(alsa_render->alsa_mixer_elem, &min, &max);
	if (min == max) {
		return -1;
	}

	logd("vol:[%ld,%ld]\n",min,max);
	return (alsa_render->vol*100)/(max-min); //[min,max] ---> [0,100]
}

s32 alsa_audio_render_set_volume(struct aic_audio_render *render,s32 vol)
{
	long min, max;
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	logd("alsa_audio_render_set_volume:%d\n",vol);
	if (alsa_render->alsa_mixer_handle && alsa_render->alsa_mixer_elem) {
    	snd_mixer_selem_get_playback_volume_range(alsa_render->alsa_mixer_elem, &min, &max);
		vol = min + vol * (max - min) / 100; //[0,100] ---> [min,max]
		logd("vol:[%ld,%ld:%d]\n",min,max,vol);
    	snd_mixer_selem_set_playback_volume_all(alsa_render->alsa_mixer_elem, vol);
		alsa_render->vol = vol;
	} else {
		loge("alsa_mixer_handle or alsa_mixer_elem are null \n");
		return -1;
	}

	return 0;
}

s32 alsa_audio_render_clear_cache(struct aic_audio_render *render)
{
	struct aic_alsa_audio_render *alsa_render = (struct aic_alsa_audio_render*)render;
	// int frames;
	if (alsa_render->alsa_handle) {

		if (snd_pcm_drop(alsa_render->alsa_handle) < 0) {
			loge("snd_pcm_drop failed");
			return -1;
		}
		if (snd_pcm_prepare(alsa_render->alsa_handle) < 0) {
			loge("snd_pcm_prepare failed");
			return -1;
		}
		if (snd_pcm_start(alsa_render->alsa_handle) < 0) {
			loge("snd_pcm_start failed");
			return -1;
		}

		// snd_pcm_prepare()
		// frames = snd_pcm_forwardable(alsa_render->alsa_handle);
		// loge("snd_pcm_forward:%d\n",frames);
		// if(frames < 0){
		// 	loge("can not snd_pcm_forwardable \n");
		// 	return -1;
		// }

		// frames = snd_pcm_forward(alsa_render->alsa_handle,frames);

		// if(frames < 0){
		// 	loge("snd_pcm_forward error\n");
		// 	return -1;
		// }
		// loge("snd_pcm_forward:%d\n",frames);
	}
	return 0;
}

s32 aic_audio_render_create(struct aic_audio_render **render)
{
	struct aic_alsa_audio_render * alsa_render;
	alsa_render = mpp_alloc(sizeof(struct aic_alsa_audio_render));

	if (alsa_render == NULL) {
		loge("mpp_alloc alsa_render fail!!!\n");
		*render = NULL;
		return -1;
	}

	memset(alsa_render,0x00,sizeof(struct aic_alsa_audio_render));
	alsa_render->status = AIC_AUDIO_STATUS_STOP;
	alsa_render->base.init = alsa_audio_render_init;
	alsa_render->base.destroy = alsa_audio_render_destroy;
	alsa_render->base.set_attr = alsa_audio_render_set_attr;
	alsa_render->base.get_attr = alsa_audio_render_get_attr;
	alsa_render->base.rend = alsa_audio_render_rend;
	alsa_render->base.get_cached_time = alsa_audio_render_get_cached_time;
	alsa_render->base.pause = alsa_audio_render_pause;
	alsa_render->base.resume = alsa_audio_render_resume;
	alsa_render->base.set_volume = alsa_audio_render_set_volume;
	alsa_render->base.get_volume = alsa_audio_render_get_volume;
	alsa_render->base.clear_cache = alsa_audio_render_clear_cache;
	*render = &alsa_render->base;

	return 0;
}

