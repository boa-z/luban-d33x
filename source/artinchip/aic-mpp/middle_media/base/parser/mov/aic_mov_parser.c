/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_mov_parser
 */
#define LOG_TAG "mov"

#include <malloc.h>
#include <string.h>
#include <stddef.h>
#include <inttypes.h>
#include <fcntl.h>
#include "aic_mov_parser.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_dec_type.h"
#include "aic_stream.h"
#include "mov.h"

s32 mov_peek(struct aic_parser * parser, struct aic_parser_packet *pkt)
{
	struct aic_mov_parser *mov_parser = (struct aic_mov_parser *)parser;

	return mov_peek_packet(mov_parser, pkt);
}

s32 mov_read(struct aic_parser * parser, struct aic_parser_packet *pkt)
{
	struct aic_mov_parser *c = (struct aic_mov_parser *)parser;

	aic_stream_seek(c->stream, c->cur_sample->pos, SEEK_SET);
	aic_stream_read(c->stream, pkt->data, c->cur_sample->size);

	return 0;
}

s32 mov_get_media_info(struct aic_parser *parser, struct aic_parser_av_media_info *media)
{
	int i;
	int64_t duration = 0;
	struct aic_av_audio_stream *audio_stream;
	struct aic_mov_parser *c = (struct aic_mov_parser *)parser;

	media->audio_track_count = 0;
	for (i=0; i<c->nb_streams; i++) {
		struct mov_stream_ctx *st = c->streams[i];
		if (st->type == MPP_MEDIA_TYPE_VIDEO) {
			media->has_video = 1;
			if (st->id == CODEC_ID_H264)
				media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_H264;
			else if (st->id == CODEC_ID_MJPEG)
				media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MJPEG;
			else if (st->id == CODEC_ID_MPEG12)
				media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MPEG12;
			else if (st->id == CODEC_ID_MPEG4)
				media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MPEG4;
			else
				media->video_stream.codec_type = -1;

			media->video_stream.width = st->width;
			media->video_stream.height = st->height;
			if (st->extra_data_size > 0) {
				media->video_stream.extra_data_size = st->extra_data_size;
				media->video_stream.extra_data = st->extra_data;
			}
		} else if (st->type == MPP_MEDIA_TYPE_AUDIO) {
			media->has_audio = 1;
			audio_stream = &media->audio_stream[media->audio_track_count];
			if (st->id == CODEC_ID_MP3)
				audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_MP3;
			else if (st->id == CODEC_ID_AAC)
				audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_AAC;
			else
				audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_UNKOWN;

			audio_stream->bits_per_sample = st->bits_per_sample;
			audio_stream->nb_channel = st->channels;
			audio_stream->sample_rate = st->sample_rate;
			if (st->extra_data_size > 0) {
				audio_stream->extra_data_size = st->extra_data_size;
				audio_stream->extra_data = st->extra_data;
			}
			audio_stream->track_id = st->audio_track_id;
			media->audio_track_count++;
		}

		if (st->duration > duration)
			duration = st->duration;
	}

	media->file_size = aic_stream_size(c->stream);
	media->seek_able = 1;
	media->duration = duration;

	return 0;
}

/*
 * Dump MOV/MP4 file-header key info. This runs after mov_read_header() has
 * parsed moov, so the per-track context (mvhd/stsd/stts/stss ...) is ready.
 * Registered as base.show_info; the demuxer calls it right after get_media_info.
 */
s32 mov_show_info(struct aic_parser *parser)
{
	int i;
	int64_t max_duration = 0;
	struct aic_mov_parser *c = (struct aic_mov_parser *)parser;

	if (c == NULL)
		return -1;

	printf("===================== MOV header info ======================\n");
	printf("Container : %s\n", c->isom ? "ISO Media (mp4/3gp)" : "MOV/QuickTime");
	printf("Source    : %s\n", c->is_network_stream ? "network" : "local");
	printf("File size : %"PRId64" B\n", aic_stream_size(c->stream));
	printf("Atoms     : find_moov=%d, find_mdat=%d\n", c->find_moov, c->find_mdat);
	printf("mvhd      : time_scale=%d, duration=%"PRId64" us\n", c->time_scale, c->duration);
	printf("Tracks    : %d (audio track: %d)\n", c->nb_streams, c->nb_audio_track);

	for (i = 0; i < c->nb_streams && i < MAX_TRACK_NUM; i++) {
		struct mov_stream_ctx *st = c->streams[i];

		if (st == NULL)
			continue;

		if (st->type == MPP_MEDIA_TYPE_VIDEO) {
			printf("  [Track %d] Video: %d x %d, codec %s(%d), time_scale %d\n",
				st->index, st->width, st->height,
				aic_codec_get_name(st->id), st->id, st->time_scale);
			printf("             frames %"PRId64", duration %02d:%02d:%02d, keyframes %d\n",
				st->nb_frames, AIC_DURATION_HMS(st->duration), st->keyframe_count);
			printf("             extra_data_size %d\n", st->extra_data_size);
		} else if (st->type == MPP_MEDIA_TYPE_AUDIO) {
			printf("  [Track %d] Audio: codec %s(%d), %d ch, %d bits, %d Hz\n",
				st->index, aic_codec_get_name(st->id), st->id,
				st->channels, st->bits_per_sample, st->sample_rate);
			printf("             samples %"PRId64", duration %02d:%02d:%02d, track_id %d\n",
				st->nb_frames, AIC_DURATION_HMS(st->duration), st->audio_track_id);
			printf("             extra_data_size %d\n", st->extra_data_size);
		} else {
			printf("  [Track %d] Other: type %d, codec %s(%d)\n",
				st->index, st->type, aic_codec_get_name(st->id), st->id);
		}

		if (st->duration > max_duration)
			max_duration = st->duration;
	}

	printf("Duration  : %02d:%02d:%02d (longest track)\n", AIC_DURATION_HMS(max_duration));
	printf("============================================================\n");
	return 0;
}

s32 mov_seek(struct aic_parser *parser, s64 time)
{
	s32 ret = 0;
	struct aic_mov_parser *mov_parser = (struct aic_mov_parser *)parser;
	ret = mov_seek_packet(mov_parser,time);
	return ret;
}

s32 mov_init(struct aic_parser *parser)
{
	struct aic_mov_parser *mov_parser = (struct aic_mov_parser *)parser;

	if (mov_read_header(mov_parser) < 0) {
		loge("mov open failed");
		return -1;
	}

	return 0;
}

s32 mov_destroy(struct aic_parser *parser)
{
	struct aic_mov_parser *mov_parser = (struct aic_mov_parser *)parser;
	if (parser == NULL) {
		return -1;
	}

	mov_close(mov_parser);
	aic_stream_close(mov_parser->stream);
	mpp_free(mov_parser);
	return 0;
}

s32 aic_mov_parser_create(unsigned char *uri, struct aic_parser **parser)
{
	s32 ret = 0;
	struct aic_mov_parser *mov_parser = NULL;

	mov_parser = (struct aic_mov_parser *)mpp_alloc(sizeof(struct aic_mov_parser));
	if (mov_parser == NULL) {
		loge("mpp_alloc aic_parser failed!!!!!\n");
		ret = -1;
		goto exit;
	}
	memset(mov_parser, 0, sizeof(struct aic_mov_parser));

	if (aic_stream_open((char *)uri, &mov_parser->stream, O_RDONLY) < 0) {
		loge("stream open fail");
		ret = -1;
		goto exit;
	}

	if ((strncmp((const char *)uri, "http://", 7) == 0) ||
		(strncmp((const char *)uri, "https://", 8) == 0)) {
		mov_parser->is_network_stream = 1;
	}
	mov_parser->base.get_media_info = mov_get_media_info;
	mov_parser->base.show_info = mov_show_info;
	mov_parser->base.peek = mov_peek;
	mov_parser->base.read = mov_read;
	mov_parser->base.control = NULL;
	mov_parser->base.destroy = mov_destroy;
	mov_parser->base.seek = mov_seek;
	mov_parser->base.init = mov_init;

	*parser = &mov_parser->base;

	return ret;

exit:
	if (mov_parser->stream) {
		aic_stream_close(mov_parser->stream);
	}
	if (mov_parser) {
		mpp_free(mov_parser);
	}
	return ret;
}
