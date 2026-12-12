/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <jianye.liang@artinchip.com>
 * Desc: PMP demuxer internal header
 */

#ifndef __PMP_H__
#define __PMP_H__

#include "aic_parser.h"
#include "aic_tag.h"

#define PMP_MAGIC         MKTAG('p','m','p','m')
#define PMP_VERSION       1
#define PMP_MAX_STREAMS   4

struct pmp_index_entry {
	uint32_t size;          /* total packet size (including 9B header) */
	uint8_t  keyframe;      /* 1 = keyframe */
};

struct pmp_stream_ctx {
	int index;
	struct aic_codec_param codecpar;
};

struct pmp_context {
	int64_t file_size;
	int nb_streams;
	int video_stream_index;
	int audio_stream_index;

	/* header fields */
	int width;
	int height;
	int video_codec;        /* 0=MPEG4, 1=H264 */
	int audio_codec;        /* 0=MP3, 1=AAC */
	int sample_rate;
	int channels;
	int tb_num;
	int tb_den;
	int audio_sub_packets;  /* audio packets per frame */

	/* index */
	int index_cnt;
	struct pmp_index_entry *index;

	/* read state */
	int cur_frame;           /* current frame index in index[] */
	int cur_sub_pkt;         /* 0=video, 1..N=audio sub-packets */
	int64_t frame_data_pos;  /* file offset of current frame data */
};

struct aic_pmp_parser {
	struct aic_parser base;
	struct aic_stream *stream;
	struct pmp_context ctx;
	struct pmp_stream_ctx *streams[PMP_MAX_STREAMS];
	uint32_t prev_sizes[16];    /* cached sub-packet sizes */
	int prev_num_sizes;         /* number of valid entries in prev_sizes */
	int64_t prev_data_pos;      /* file offset where current frame's payload data starts */
};

int pmp_read_header(struct aic_pmp_parser *s);
void pmp_read_close(struct aic_pmp_parser *s);
int pmp_peek_packet(struct aic_pmp_parser *s, struct aic_parser_packet *pkt);
int pmp_read_packet(struct aic_pmp_parser *s, struct aic_parser_packet *pkt);

#endif /* __PMP_H__ */
