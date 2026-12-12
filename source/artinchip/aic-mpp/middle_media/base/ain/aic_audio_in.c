/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: aic_ain — ALSA PCM capture implementation
 */

#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <alsa/asoundlib.h>
#include <dirent.h>

#include "aic_audio_in.h"
#include "mpp_log.h"
#include "mpp_mem.h"

#define DEV_AMIC_DEFAULT "hw:0,1"

struct aic_ain_priv {
	struct aic_ain base;

	snd_pcm_t *handle;
	snd_pcm_hw_params_t *hw_params;

	s32 channels;
	s32 sample_rate;
	s32 bits_per_sample;
	s32 period_frames;
	s32 period_count;

	s32 paused;

	s32 period_bytes;
};

static s32 alsa_ain_init(struct aic_ain *a, const char *dev_id)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;
	int ret;

	if (!dev_id)
		dev_id = DEV_AMIC_DEFAULT;

	ret = snd_pcm_open(&c->handle, dev_id, SND_PCM_STREAM_CAPTURE, 0);
	if (ret < 0) {
		loge("snd_pcm_open(%s) failed: %s", dev_id, snd_strerror(ret));
		return -1;
	}

	ret = snd_pcm_hw_params_malloc(&c->hw_params);
	if (ret < 0) {
		loge("snd_pcm_hw_params_malloc(%s) failed: %s", dev_id, snd_strerror(ret));
		snd_pcm_close(c->handle);
		c->handle = NULL;
		return -1;
	}
	snd_pcm_hw_params_any(c->handle, c->hw_params);

	logi("capture device %s opened", dev_id);
	return 0;
}

static s32 alsa_ain_destroy(struct aic_ain *a)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;

	if (c->handle) {
		snd_pcm_drop(c->handle);
		snd_pcm_close(c->handle);
		c->handle = NULL;
	}

	if (c->hw_params) {
		snd_pcm_hw_params_free(c->hw_params);
		c->hw_params = NULL;
	}

	mpp_free(c);
	return 0;
}

static s32 alsa_ain_set_attr(struct aic_ain *a,
			struct aic_ain_attr *attr)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;
	snd_pcm_format_t fmt;
	unsigned int val;
	int dir = 0;
	int ret;

	if (!c->handle || !attr)
		return -1;

	c->channels       = attr->channels;
	c->sample_rate    = attr->sample_rate;
	c->bits_per_sample = attr->bits_per_sample;
	c->period_frames  = attr->period_frames;
	c->period_count   = attr->period_count;

	/* set format */
	switch (c->bits_per_sample) {
	case 16:
		fmt = SND_PCM_FORMAT_S16_LE;
		break;
	case 24:
		fmt = SND_PCM_FORMAT_S24_LE;
		break;
	case 32:
		fmt = SND_PCM_FORMAT_S32_LE;
		break;
	default:
		fmt = SND_PCM_FORMAT_S16_LE;
		c->bits_per_sample = 16;
		break;
	}

	snd_pcm_hw_params_set_access(c->handle, c->hw_params,
				     SND_PCM_ACCESS_RW_INTERLEAVED);
	snd_pcm_hw_params_set_format(c->handle, c->hw_params, fmt);

	val = c->sample_rate > 0 ? c->sample_rate : 16000;
	snd_pcm_hw_params_set_rate_near(c->handle, c->hw_params, &val, &dir);
	c->sample_rate = val;

	val = c->channels > 0 ? c->channels : 1;
	snd_pcm_hw_params_set_channels_near(c->handle, c->hw_params, &val);
	c->channels = val;

	val = c->period_frames;
	snd_pcm_hw_params_set_period_size_near(c->handle, c->hw_params,
					       (snd_pcm_uframes_t *)&val, &dir);
	c->period_frames = (int)val;

	val = c->period_count;
	snd_pcm_hw_params_set_periods_near(c->handle, c->hw_params, &val, &dir);
	c->period_count = val;

	ret = snd_pcm_hw_params(c->handle, c->hw_params);
	if (ret < 0) {
		loge("snd_pcm_hw_params failed: %s", snd_strerror(ret));
		return -1;
	}

	/* compute period size in bytes */
	snd_pcm_hw_params_get_period_size(c->hw_params, (snd_pcm_uframes_t *)&val, &dir);
	c->period_frames = (int)val;
	c->period_bytes  = c->period_frames * c->channels *
			   (c->bits_per_sample / 8);

	snd_pcm_prepare(c->handle);

	logi("capture configured: %d Hz, %d ch, %d bits, period %d frames",
	     c->sample_rate, c->channels, c->bits_per_sample, c->period_frames);

	return 0;
}

static s32 alsa_ain_get_attr(struct aic_ain *a, struct aic_ain_attr *attr)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;

	if (!attr)
		return -1;

	attr->channels        = c->channels;
	attr->sample_rate     = c->sample_rate;
	attr->bits_per_sample = c->bits_per_sample;
	attr->period_frames   = c->period_frames;
	attr->period_count    = c->period_count;

	return 0;
}

static s32 alsa_ain_read(struct aic_ain *a, void *buf, s32 len)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;
	snd_pcm_sframes_t frames;
	s32 total = 0;
	u8 *p = buf;
	int ret;

	if (!c->handle || !buf)
		return -1;

	if (c->paused)
		return 0;

	while (total < len) {
		s32 want = len - total;
		s32 max_frames = want / (c->channels * c->bits_per_sample / 8);
		if (max_frames <= 0)
			max_frames = c->period_frames;

		frames = snd_pcm_readi(c->handle, p + total, max_frames);
		if (frames < 0) {
			if (frames == -EAGAIN)
				continue;
			/* xrun, try to recover */
			ret = snd_pcm_recover(c->handle, frames, 1);
			if (ret < 0) {
				loge("snd_pcm_readi failed: %s",
				     snd_strerror(frames));
				return -1;
			}
			continue;
		}
		s32 bytes = frames * c->channels * (c->bits_per_sample / 8);
		total += bytes;
	}

	return total;
}

static s32 alsa_ain_pause(struct aic_ain *a, s32 enable)
{
	struct aic_ain_priv *c = (struct aic_ain_priv *)a;

	if (enable && !c->paused) {
		snd_pcm_drop(c->handle);
		snd_pcm_prepare(c->handle);
		c->paused = 1;
	} else if (!enable && c->paused) {
		snd_pcm_start(c->handle);
		c->paused = 0;
	}
	return 0;
}

s32 aic_ain_create(struct aic_ain **capture)
{
	struct aic_ain_priv *c;

	c = (struct aic_ain_priv *)mpp_alloc(sizeof(*c));
	if (!c) {
		loge("mpp_alloc failed");
		return -1;
	}
	memset(c, 0, sizeof(*c));

	c->base.init      = alsa_ain_init;
	c->base.destroy   = alsa_ain_destroy;
	c->base.set_attr  = alsa_ain_set_attr;
	c->base.get_attr  = alsa_ain_get_attr;
	c->base.read      = alsa_ain_read;
	c->base.pause     = alsa_ain_pause;

	*capture = &c->base;
	return 0;
}

s32 aic_ain_get_capacity(struct aic_ain_caps *caps)
{
	if (!caps)
		return -1;

	DIR *d = opendir("/sys/class/sound");
	struct dirent *e;
	int count = 0;

	if (!d)
		return 0;

	while ((e = readdir(d)) != NULL) {
		/* match pcmC{d}D{n}c — capture device entries */
		const char *name = e->d_name;
		if (strncmp(name, "pcmC", 4) == 0) {
			int len = strlen(name);
			if (len > 0 && name[len - 1] == 'c')
				count++;
		}
	}
	closedir(d);
	caps->max_devices = count > AIC_AIN_DEV_NUM_MAX ?
		AIC_AIN_DEV_NUM_MAX : count;
	/* device 0 (hw:0,0) reserved, amic starts from hw:0,1 */
	if (caps->max_devices > 0)
		caps->max_devices--;
	logd("max_devices %d", caps->max_devices);
	return 0;
}
