/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <jianye.liang@artinchip.com>
 * Desc: PMP (PlayStation Portable Movie) demuxer
 *
 */

#define LOG_TAG "pmp"

// #define PMP_DEBUG 1

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "pmp.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "aic_stream.h"

static inline uint32_t rl32(const unsigned char *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24);
}

static int aac_sample_rate_idx(int sr)
{
	static const int tab[] = {
		96000, 88200, 64000, 48000, 44100, 32000,
		24000, 22050, 16000, 12000, 11025, 8000, 7350,
	};
	int i;
	for (i = 0; i < (int)(sizeof(tab) / sizeof(tab[0])); i++) {
		if (tab[i] == sr)
			return i;
	}
	return 4; /* default: 44100 */
}

/*
 * Generate a 2-byte AAC AudioSpecificConfig.
 *   [15:11] audioObjectType      = 2 (AAC-LC)
 *   [10:7]  samplingFreqIndex
 *   [6:3]   channelConfiguration
 *   [2:0]   frameLenFlag=0, dependsOnCoreCoder=0, extFlag=0
 */
static void aac_make_asc(unsigned char asc[2], int sample_rate, int channels)
{
	int idx = aac_sample_rate_idx(sample_rate);
	int obj = 2; /* AAC-LC */

	asc[0] = (unsigned char)((obj << 3) | (idx >> 1));
	asc[1] = (unsigned char)((idx << 7) | (channels << 3));
}

static struct pmp_stream_ctx *add_stream(struct aic_pmp_parser *s,
					 int media_type)
{
	struct pmp_stream_ctx *st;

	if (s->ctx.nb_streams >= PMP_MAX_STREAMS) {
		loge("too many streams (%d >= %d)",
		     s->ctx.nb_streams, PMP_MAX_STREAMS);
		return NULL;
	}

	st = (struct pmp_stream_ctx *)mpp_alloc(sizeof(*st));
	if (!st) {
		loge("mpp_alloc stream_ctx failed");
		return NULL;
	}
	memset(st, 0, sizeof(*st));

	st->index = s->ctx.nb_streams;
	st->codecpar.codec_type = media_type;

	if (media_type == MPP_MEDIA_TYPE_VIDEO) {
		st->codecpar.width  = s->ctx.width;
		st->codecpar.height = s->ctx.height;
		switch (s->ctx.video_codec) {
		case 0:
			st->codecpar.codec_id = CODEC_ID_MPEG4;
			break;
		case 1:
			st->codecpar.codec_id = CODEC_ID_H264;
			break;
		default:
			loge("unsupported video codec %d", s->ctx.video_codec);
			mpp_free(st);
			return NULL;
		}
		s->ctx.video_stream_index = s->ctx.nb_streams;
	} else {
		switch (s->ctx.audio_codec) {
		case 0:
			st->codecpar.codec_id = CODEC_ID_MP3;
			break;
		case 1:
			st->codecpar.codec_id = CODEC_ID_AAC;
			break;
		default:
			loge("unsupported audio codec %d", s->ctx.audio_codec);
			mpp_free(st);
			return NULL;
		}
		st->codecpar.sample_rate = s->ctx.sample_rate;
		st->codecpar.channels    = s->ctx.channels;
		st->codecpar.bits_per_coded_sample = 16;
		if (s->ctx.audio_stream_index < 0)
			s->ctx.audio_stream_index = s->ctx.nb_streams;

		/* AAC needs AudioSpecificConfig as extra data */
		if (st->codecpar.codec_id == CODEC_ID_AAC) {
			st->codecpar.extradata = (uint8_t *)mpp_alloc(2);
			if (st->codecpar.extradata) {
				st->codecpar.extradata_size = 2;
				aac_make_asc(st->codecpar.extradata,
					     s->ctx.sample_rate, s->ctx.channels);
			}
		}
	}

	s->streams[s->ctx.nb_streams] = st;
	s->ctx.nb_streams++;
	return st;
}

static int pmp_probe(struct aic_pmp_parser *s)
{
	unsigned char buf[8];
	int len;

	len = aic_stream_read(s->stream, buf, 8);
	if (len < 8) {
		loge("read probe data failed (%d bytes)", len);
		return -1;
	}

	if (rl32(buf) != PMP_MAGIC || rl32(buf + 4) != PMP_VERSION) {
		loge("not a valid PMP file (magic/version mismatch)");
		return -1;
	}

	aic_stream_seek(s->stream, 0, SEEK_SET);
	return 0;
}

static int pmp_parse_header(struct aic_pmp_parser *s)
{
	struct pmp_context *ctx = &s->ctx;
	int i, num_audio_streams;

	/* skip magic + version (already consumed by probe) */
	aic_stream_seek(s->stream, 8, SEEK_SET);

	ctx->video_codec = aic_stream_rl32(s->stream);
	ctx->index_cnt   = aic_stream_rl32(s->stream);
	ctx->width       = aic_stream_rl32(s->stream);
	ctx->height      = aic_stream_rl32(s->stream);
	ctx->tb_num      = aic_stream_rl32(s->stream);
	ctx->tb_den      = aic_stream_rl32(s->stream);
	ctx->audio_codec = aic_stream_rl32(s->stream);

	/* validate video codec */
	if (ctx->video_codec != 0 && ctx->video_codec != 1) {
		loge("unsupported video codec %d (only 0=MPEG4, 1=H264)",
		     ctx->video_codec);
		return -1;
	}
	/* validate audio codec */
	if (ctx->audio_codec != 0 && ctx->audio_codec != 1) {
		loge("unsupported audio codec %d (only 0=MP3, 1=AAC)",
		     ctx->audio_codec);
		return -1;
	}
	/* basic sanity */
	if (ctx->index_cnt == 0 || ctx->index_cnt > 500000) {
		loge("invalid index_cnt %d", ctx->index_cnt);
		return -1;
	}

	if (ctx->width == 0 || ctx->height == 0) {
		loge("invalid resolution %dx%d", ctx->width, ctx->height);
		return -1;
	}

	int total_streams = aic_stream_rl16(s->stream) + 1;
	num_audio_streams = total_streams - 1;

	aic_stream_seek(s->stream, 10, SEEK_CUR);

	ctx->sample_rate = aic_stream_rl32(s->stream);
	ctx->channels    = aic_stream_rl32(s->stream) + 1;

	if (num_audio_streams > 0 && ctx->sample_rate == 0) {
		loge("audio stream present but sample_rate is 0");
		return -1;
	}

#ifdef PMP_DEBUG
	printf("[pmp] header: vc=%d ac=%d %dx%d tb=%d/%d sr=%d ch=%d"
	       " idx=%d streams=%d\n",
	       ctx->video_codec, ctx->audio_codec,
	       ctx->width, ctx->height, ctx->tb_num, ctx->tb_den,
	       ctx->sample_rate, ctx->channels,
	       ctx->index_cnt, total_streams);
#endif

	/* create streams */
	if (!add_stream(s, MPP_MEDIA_TYPE_VIDEO)) {
		loge("add_stream video failed");
		return -1;
	}

	for (i = 0; i < num_audio_streams; i++) {
		if (!add_stream(s, MPP_MEDIA_TYPE_AUDIO)) {
			loge("add_stream audio[%d] failed", i);
			return -1;
		}
	}

	return 0;
}

static int pmp_read_index(struct aic_pmp_parser *s)
{
	struct pmp_context *ctx = &s->ctx;
	int i;

	ctx->index = (struct pmp_index_entry *)mpp_alloc(
		ctx->index_cnt * sizeof(*ctx->index));
	if (!ctx->index) {
		loge("mpp_alloc index failed (%d entries)", ctx->index_cnt);
		return -1;
	}

	for (i = 0; i < ctx->index_cnt; i++) {
		uint32_t v = aic_stream_rl32(s->stream);
		ctx->index[i].keyframe = v & 1;
		ctx->index[i].size     = v >> 1;
	}
#ifdef PMP_DEBUG
	printf("[pmp] index: %d entries, data at offset %lld\n",
	       ctx->index_cnt,
	       (long long)aic_stream_tell(s->stream));
#endif
	return 0;
}

int pmp_read_header(struct aic_pmp_parser *s)
{
	if (pmp_probe(s) < 0) {
		loge("pmp_probe failed");
		return -1;
	}

	s->ctx.file_size          = aic_stream_size(s->stream);
	s->ctx.video_stream_index = -1;
	s->ctx.audio_stream_index = -1;

	if (pmp_parse_header(s) < 0) {
		loge("pmp_parse_header failed");
		return -1;
	}
	if (pmp_read_index(s) < 0) {
		loge("pmp_read_index failed");
		return -1;
	}

	/* data starts right after the index table */
	s->ctx.frame_data_pos = aic_stream_tell(s->stream);
	s->ctx.cur_frame      = 0;
	s->ctx.cur_sub_pkt    = 0;
	s->prev_num_sizes     = 0;
	s->prev_data_pos      = 0;

	logi("pmp: %d frames %dx%d, vc=%d ac=%d %dHz %dch, %d streams",
	     s->ctx.index_cnt, s->ctx.width, s->ctx.height,
	     s->ctx.video_codec, s->ctx.audio_codec,
	     s->ctx.sample_rate, s->ctx.channels, s->ctx.nb_streams);
	return 0;
}

void pmp_read_close(struct aic_pmp_parser *s)
{
	int i;

	for (i = 0; i < s->ctx.nb_streams; i++) {
		if (s->streams[i]->codecpar.extradata)
			mpp_free(s->streams[i]->codecpar.extradata);
		mpp_free(s->streams[i]);
	}
	mpp_free(s->ctx.index);

	s->ctx.nb_streams = 0;
	s->ctx.index      = NULL;
}

static int read_frame_header_at(struct aic_pmp_parser *s,
				int frame, int64_t frame_pos,
				uint32_t *sizes, int max_sizes)
{
	struct pmp_context *ctx = &s->ctx;
	unsigned char hdr[9 + 16 * 4]; /* max: 9 + 64 = 73 bytes */
	unsigned char *p;
	uint32_t total;
	int num_audio, num_sizes, i;

	if (frame < 0 || frame >= ctx->index_cnt)
		return -1;

	total = ctx->index[frame].size;
	if (total < 9) {
		loge("frame[%d] invalid size %u", frame, total);
		return -1;
	}

	aic_stream_seek(s->stream, frame_pos, SEEK_SET);

	/* read 9-byte base header to get num_audio */
	if (aic_stream_read(s->stream, hdr, 9) < 9) {
		loge("read frame[%d] base header failed", frame);
		return -1;
	}

	p = hdr;
	num_audio = p[0];                     /* 1 B */
	p += 9;                               /* + 8 B reserved */

	/* 1 video + (nb_audio_streams × num_audio) audio sub-packets */
	num_sizes = 1;
	if (ctx->nb_streams > 1)
		num_sizes += (ctx->nb_streams - 1) * num_audio;
	if (num_sizes > max_sizes) {
		logw("frame[%d] num_sizes %d exceeds max %d, truncating",
		     frame, num_sizes, max_sizes);
		num_sizes = max_sizes;
	}

	/* read size table */
	if (aic_stream_read(s->stream, p, num_sizes * 4) < num_sizes * 4) {
		loge("read frame[%d] size table failed", frame);
		return -1;
	}

	for (i = 0; i < num_sizes; i++) {
		sizes[i] = rl32(p);
		p += 4;
	}

	/* validate sizes don't exceed frame total */
	uint32_t sum = 0;
	for (i = 0; i < num_sizes; i++)
		sum += sizes[i];
	if (sum > total - 9U - (uint32_t)num_sizes * 4) {
		logw("frame[%d] sub-pkt sum %u exceeds frame payload",
		     frame, sum);
	}

	ctx->audio_sub_packets = num_audio;
#ifdef PMP_DEBUG
	printf("[pmp] frame[%d] total=%u aud=%d nsizes=%d sizes:",
	       frame, total, num_audio, num_sizes);
	for (i = 0; i < num_sizes; i++)
		printf(" %u", sizes[i]);
	printf("\n");
#endif
	return num_sizes;
}

static int read_frame_header(struct aic_pmp_parser *s,
			     uint32_t *sizes, int max_sizes)
{
	struct pmp_context *ctx = &s->ctx;
	return read_frame_header_at(s, ctx->cur_frame,
				    ctx->frame_data_pos, sizes, max_sizes);
}

/* PTS for the n-th sub-packet of the given frame */
static int64_t calc_pts(struct aic_pmp_parser *s, int frame, int sub)
{
	struct pmp_context *ctx = &s->ctx;
	int64_t base;

	if (ctx->tb_den <= 0)
		return 0;

	base = (int64_t)frame * ctx->tb_num * 1000000LL / ctx->tb_den;

	/* audio sub-packets get a slight intra-frame offset */
	if (sub > 0 && ctx->sample_rate > 0)
		base += (int64_t)sub * 1000000LL / ctx->sample_rate;

	return base;
}

static int get_stream_index(struct aic_pmp_parser *s, int sub_pkt)
{
	struct pmp_context *ctx = &s->ctx;

	if (sub_pkt == 0 || ctx->nb_streams <= 1)
		return ctx->video_stream_index;

	int ai = (sub_pkt - 1) / ctx->audio_sub_packets;
	if (ctx->audio_sub_packets == 0)
		ai = 0;

	int stream_idx = ctx->audio_stream_index + ai;
	if (stream_idx >= ctx->nb_streams)
		stream_idx = ctx->audio_stream_index;

	return stream_idx;
}

int pmp_peek_packet(struct aic_pmp_parser *s, struct aic_parser_packet *pkt)
{
	struct pmp_context *ctx = &s->ctx;
	uint32_t sizes[16];
	int num_sizes, stream_idx, size;
	int64_t pts;
	int scan_sub, scan_frame;
	int64_t scan_pos;

	memset(pkt, 0, sizeof(*pkt));

	scan_sub   = ctx->cur_sub_pkt;
	scan_frame = ctx->cur_frame;
	scan_pos   = ctx->frame_data_pos;

	while (1) {
		if (scan_frame >= ctx->index_cnt) {
			pkt->flag = PACKET_FLAG_EOS;
			pkt->size = 0;
			return PARSER_EOS;
		}

		num_sizes = read_frame_header_at(s, scan_frame, scan_pos,
						 sizes, 16);
		if (num_sizes <= 0) {
			logw("peek: read_frame_header_at failed at frame %d",
			     scan_frame);
			pkt->flag = PACKET_FLAG_EOS;
			pkt->size = 0;
			return PARSER_EOS;
		}

		/* scan within this frame for a non-empty sub-packet */
		while (scan_sub < num_sizes) {
			if (sizes[scan_sub] > 0) {
				size = (int)sizes[scan_sub];
				goto found;
			}
			scan_sub++;
		}

		/* all remaining sub-packets empty — advance to next frame */
		scan_sub = 0;
		scan_pos += ctx->index[scan_frame].size;
		scan_frame++;
	}

found:
	pts = calc_pts(s, scan_frame, scan_sub);
	stream_idx = get_stream_index(s, scan_sub);

	pkt->stream_index = stream_idx;
	pkt->type = s->streams[stream_idx]->codecpar.codec_type;
	pkt->pts  = pts;
	pkt->dts  = pts;
	pkt->size = size;
	pkt->data = NULL;

	if (stream_idx == ctx->video_stream_index &&
	    ctx->index[scan_frame].keyframe)
		pkt->flag |= PACKET_FLAG_KEY;

	return PARSER_OK;
}

int pmp_read_packet(struct aic_pmp_parser *s, struct aic_parser_packet *pkt)
{
	struct pmp_context *ctx = &s->ctx;
	uint32_t sizes[16];
	int num_sizes, stream_idx, size;
	int64_t pts;
	int is_last;

	if (ctx->cur_frame >= ctx->index_cnt) {
		pkt->flag = PACKET_FLAG_EOS;
		pkt->size = 0;
		return PARSER_EOS;
	}

	/* read frame header if at sub_pkt 0, else reuse cached sizes */
	if (ctx->cur_sub_pkt == 0) {
		aic_stream_seek(s->stream, ctx->frame_data_pos, SEEK_SET);
		num_sizes = read_frame_header(s, sizes, 16);
		if (num_sizes <= 0) {
			logw("read: read_frame_header failed at frame %d",
			     ctx->cur_frame);
			pkt->flag = PACKET_FLAG_EOS;
			pkt->size = 0;
			return PARSER_EOS;
		}
		/* cache for subsequent sub-packet reads */
		s->prev_num_sizes = num_sizes;
		memcpy(s->prev_sizes, sizes, num_sizes * sizeof(uint32_t));
		/* remember where payload data starts (right after header) */
		s->prev_data_pos = aic_stream_tell(s->stream);
	} else {
		num_sizes = s->prev_num_sizes;
		memcpy(sizes, s->prev_sizes, num_sizes * sizeof(uint32_t));
	}

	/* skip empty sub-packets; stream stays at first non-empty one */
	while (1) {
		stream_idx = get_stream_index(s, ctx->cur_sub_pkt);

		if (ctx->cur_sub_pkt < num_sizes &&
		    sizes[ctx->cur_sub_pkt] > 0) {
			size = (int)sizes[ctx->cur_sub_pkt];
			break;
		}

		/* empty sub-packet — advance past it (no stream skip, size=0) */
		ctx->cur_sub_pkt++;
		if (ctx->cur_sub_pkt >= num_sizes) {
			ctx->cur_sub_pkt = 0;
			ctx->cur_frame++;
			ctx->frame_data_pos +=
				ctx->index[ctx->cur_frame - 1].size;
		}

		if (ctx->cur_frame >= ctx->index_cnt) {
			pkt->flag = PACKET_FLAG_EOS;
			pkt->size = 0;
			return PARSER_EOS;
		}

		if (ctx->cur_sub_pkt == 0) {
			aic_stream_seek(s->stream,
					ctx->frame_data_pos,
					SEEK_SET);
			num_sizes = read_frame_header(s, sizes, 16);
			if (num_sizes <= 0) {
				logw("read: read_frame_header failed at"
				     " frame %d (empty skip loop)",
				     ctx->cur_frame);
				pkt->flag = PACKET_FLAG_EOS;
				pkt->size = 0;
				return PARSER_EOS;
			}
			s->prev_num_sizes = num_sizes;
			memcpy(s->prev_sizes, sizes,
			       num_sizes * sizeof(uint32_t));
			s->prev_data_pos = aic_stream_tell(s->stream);
		}
	}

	pts = calc_pts(s, ctx->cur_frame, ctx->cur_sub_pkt);

	if (ctx->cur_sub_pkt > 0) {
		uint32_t offset = 0;
		int i;
		for (i = 0; i < ctx->cur_sub_pkt; i++)
			offset += sizes[i];
		aic_stream_seek(s->stream, s->prev_data_pos + offset, SEEK_SET);
	}

	/* read sub-packet data directly into caller's buffer */
	if (pkt->data) {
		if (aic_stream_read(s->stream, pkt->data, size) < size) {
			logw("read: short read for frame[%d].sub[%d]",
			     ctx->cur_frame, ctx->cur_sub_pkt);
			pkt->flag = PACKET_FLAG_EOS;
			pkt->size = 0;
			return PARSER_EOS;
		}
	} else {
		aic_stream_seek(s->stream, size, SEEK_CUR);
	}
	pkt->size = size;
	pkt->stream_index = stream_idx;
	pkt->type = s->streams[stream_idx]->codecpar.codec_type;
	pkt->pts  = pts;
	pkt->dts  = pts;

	if (stream_idx == ctx->video_stream_index &&
	    ctx->index[ctx->cur_frame].keyframe)
		pkt->flag |= PACKET_FLAG_KEY;

	/* advance sub-packet index */
	ctx->cur_sub_pkt++;
	if (ctx->cur_sub_pkt >= num_sizes) {
		ctx->cur_sub_pkt = 0;
		ctx->cur_frame++;
		ctx->frame_data_pos = aic_stream_tell(s->stream);
	}

	/* tag EOS on the last sub-packet of the last frame */
	is_last = (ctx->cur_frame >= ctx->index_cnt &&
		   ctx->cur_sub_pkt == 0);
	if (is_last)
		pkt->flag |= PACKET_FLAG_EOS;

#ifdef PMP_DEBUG
	printf("[pmp] read frame[%d].sub[%d] stream=%d size=%d pts=%lld%s%s\n",
	       ctx->cur_frame > 0 ? ctx->cur_frame - 1 : 0,
	       ctx->cur_sub_pkt > 0 ? ctx->cur_sub_pkt - 1 : num_sizes - 1,
	       stream_idx, size, (long long)pts,
	       (pkt->flag & PACKET_FLAG_KEY) ? " KEY" : "",
	       is_last ? " EOS" : "");
#endif

	return PARSER_OK;
}
