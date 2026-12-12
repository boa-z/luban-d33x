/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <jianye.liang@artinchip.com>
 * Desc: aic pmp parser
 */

#define LOG_TAG "pmp_parse"

#include <malloc.h>
#include <string.h>
#include <fcntl.h>
#include <inttypes.h>

#include "aic_pmp_parser.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_dec_type.h"
#include "aic_stream.h"
#include "aic_parser.h"
#include "pmp.h"

static s32 pmp_peek(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	return pmp_peek_packet(p, pkt);
}

static s32 pmp_read(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	return pmp_read_packet(p, pkt);
}

static s32 pmp_get_media_info(struct aic_parser *parser,
			      struct aic_parser_av_media_info *media)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	int i;

	memset(media, 0, sizeof(*media));
	if (p->ctx.tb_den > 0)
		media->duration = (int64_t)p->ctx.index_cnt *
				  p->ctx.tb_num * 1000000LL / p->ctx.tb_den;
	else
		media->duration = 0;
	media->audio_track_count = 0;

	for (i = 0; i < p->ctx.nb_streams; i++) {
		struct pmp_stream_ctx *st = p->streams[i];

		if (st->codecpar.codec_type == MPP_MEDIA_TYPE_VIDEO) {
			media->has_video = 1;
			if (st->codecpar.codec_id == CODEC_ID_H264)
				media->video_stream.codec_type =
					MPP_CODEC_VIDEO_DECODER_H264;
			else if (st->codecpar.codec_id == CODEC_ID_MPEG4)
				media->video_stream.codec_type =
					MPP_CODEC_VIDEO_DECODER_MPEG4;
			media->video_stream.width  = st->codecpar.width;
			media->video_stream.height = st->codecpar.height;
			if (st->codecpar.extradata_size > 0) {
				media->video_stream.extra_data_size =
					st->codecpar.extradata_size;
				media->video_stream.extra_data =
					st->codecpar.extradata;
			}
		} else if (st->codecpar.codec_type == MPP_MEDIA_TYPE_AUDIO) {
			struct aic_av_audio_stream *astream =
				&media->audio_stream[media->audio_track_count];

			media->has_audio = 1;
			if (st->codecpar.codec_id == CODEC_ID_MP3)
				astream->codec_type = MPP_CODEC_AUDIO_DECODER_MP3;
			else if (st->codecpar.codec_id == CODEC_ID_AAC)
				astream->codec_type = MPP_CODEC_AUDIO_DECODER_AAC;

			astream->bits_per_sample = st->codecpar.bits_per_coded_sample;
			astream->nb_channel      = st->codecpar.channels;
			astream->sample_rate     = st->codecpar.sample_rate;
			if (st->codecpar.extradata_size > 0) {
				astream->extra_data_size =
					st->codecpar.extradata_size;
				astream->extra_data =
					st->codecpar.extradata;
			}
			media->audio_track_count++;
		}
	}

	media->file_size = p->ctx.file_size;
	return 0;
}

/* Dump PMP file-header key info parsed from the pmpm header. */
static s32 pmp_show_info(struct aic_parser *parser)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	int64_t duration = 0;

	if (p == NULL)
		return -1;

	if (p->ctx.tb_den > 0)
		duration = (int64_t)p->ctx.index_cnt * p->ctx.tb_num *
			   1000000LL / p->ctx.tb_den;

	printf("===================== PMP header info ======================\n");
	printf("File size : %"PRId64" B\n", (int64_t)p->ctx.file_size);
	printf("Duration  : %02d:%02d:%02d\n", AIC_DURATION_HMS(duration));
	printf("Streams   : %d (video idx %d, audio idx %d)\n",
		p->ctx.nb_streams, p->ctx.video_stream_index,
		p->ctx.audio_stream_index);
	printf("Video     : %d x %d, codec %s\n",
		p->ctx.width, p->ctx.height,
		p->ctx.video_codec == 1 ? "H264" : "MPEG4");
	printf("Audio     : codec %s, %d ch, %d Hz, sub_packets %d\n",
		p->ctx.audio_codec == 1 ? "AAC" : "MP3",
		p->ctx.channels, p->ctx.sample_rate, p->ctx.audio_sub_packets);
	printf("Timebase  : %d/%d, index_cnt %d\n",
		p->ctx.tb_num, p->ctx.tb_den, p->ctx.index_cnt);
	printf("============================================================\n");
	return 0;
}

static s32 pmp_init(struct aic_parser *parser)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	if (pmp_read_header(p) < 0) {
		loge("pmp init failed");
		return -1;
	}
	return 0;
}

static s32 pmp_control(struct aic_parser *parser, enum parse_command cmd,
		       void *params)
{
	return 0;
}

static s32 pmp_seek(struct aic_parser *parser, s64 time)
{
	return 0;
}

static s32 pmp_destroy(struct aic_parser *parser)
{
	struct aic_pmp_parser *p = (struct aic_pmp_parser *)parser;
	if (!p)
		return -1;

	pmp_read_close(p);
	aic_stream_close(p->stream);
	mpp_free(p);
	return 0;
}

s32 aic_pmp_parser_create(unsigned char *uri, struct aic_parser **parser)
{
	s32 ret = 0;
	struct aic_pmp_parser *p = NULL;

	p = (struct aic_pmp_parser *)mpp_alloc(sizeof(*p));
	if (!p) {
		loge("mpp_alloc aic_pmp_parser failed");
		ret = -1;
		goto exit;
	}
	memset(p, 0, sizeof(*p));

	if (aic_stream_open((char *)uri, &p->stream, O_RDONLY) < 0) {
		loge("stream open fail");
		ret = -1;
		goto exit;
	}

	p->base.get_media_info = pmp_get_media_info;
	p->base.show_info      = pmp_show_info;
	p->base.peek           = pmp_peek;
	p->base.read           = pmp_read;
	p->base.control        = pmp_control;
	p->base.destroy        = pmp_destroy;
	p->base.seek           = pmp_seek;
	p->base.init           = pmp_init;

	*parser = &p->base;
	return ret;

exit:
	if (p) {
		if (p->stream)
			aic_stream_close(p->stream);
		mpp_free(p);
	}
	return ret;
}
