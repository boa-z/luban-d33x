/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: aic_avi_parser
 */
#define LOG_TAG "avi_parse"

#include <malloc.h>
#include <string.h>
#include <stddef.h>
#include <fcntl.h>
#include <inttypes.h>
#include "aic_avi_parser.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_dec_type.h"
#include "aic_stream.h"
#include "aic_parser.h"
#include "avi.h"

s32 avi_peek(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
    struct aic_avi_parser *avi_parse_parser = (struct aic_avi_parser *)parser;

    return avi_peek_packet(avi_parse_parser, pkt);
}

s32 avi_read(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
    struct aic_avi_parser *avi_parse_parser = (struct aic_avi_parser *)parser;

    return avi_read_packet(avi_parse_parser, pkt);
}

s32 avi_get_media_info(struct aic_parser *parser,
                       struct aic_parser_av_media_info *media)
{
    int i;
    int64_t duration = 0;
    struct aic_av_audio_stream *audio_stream;
    struct aic_avi_parser *c = (struct aic_avi_parser *)parser;

    media->audio_track_count = 0;
    for (i = 0; i < c->nb_streams; i++) {
        struct avi_stream_ctx *st = c->streams[i];
        if (st->codecpar.codec_type == MPP_MEDIA_TYPE_VIDEO) {
            media->has_video = 1;
            if (st->codecpar.codec_id == CODEC_ID_H264)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_H264;
            else if (st->codecpar.codec_id == CODEC_ID_MJPEG)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MJPEG;
            else if (st->codecpar.codec_id == CODEC_ID_MPEG12)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MPEG12;
            else if (st->codecpar.codec_id == CODEC_ID_MPEG4)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MPEG4;
            else
                media->video_stream.codec_type = -1;

            media->video_stream.width = st->codecpar.width;
            media->video_stream.height = st->codecpar.height;
            if (st->codecpar.extradata_size > 0) {
                media->video_stream.extra_data_size =
                    st->codecpar.extradata_size;
                media->video_stream.extra_data = st->codecpar.extradata;
            }
        } else if (st->codecpar.codec_type == MPP_MEDIA_TYPE_AUDIO) {
            media->has_audio = 1;
            audio_stream = &media->audio_stream[media->audio_track_count];
            if (st->codecpar.codec_id == CODEC_ID_MP3)
                audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_MP3;
            else if (st->codecpar.codec_id == CODEC_ID_AAC)
                audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_AAC;
            else
                audio_stream->codec_type = MPP_CODEC_AUDIO_DECODER_UNKOWN;

            audio_stream->bits_per_sample =
                st->codecpar.bits_per_coded_sample;
            audio_stream->nb_channel = st->codecpar.channels;
            audio_stream->sample_rate = st->codecpar.sample_rate;
            if (st->codecpar.extradata_size > 0) {
                audio_stream->extra_data_size =
                    st->codecpar.extradata_size;
                audio_stream->extra_data = st->codecpar.extradata;
            }
            audio_stream->track_id = st->codecpar.audio_track_id;
            media->audio_track_count++;
        } else {
            loge("unknown stream(%d) type: %d", i, st->codecpar.codec_type);
        }

        if (st->duration > duration)
            duration = st->duration;
    }

    media->file_size = aic_stream_size(c->stream);
    media->seek_able = 1;
    media->duration = duration;

    return 0;
}

/* Dump AVI(RIFF) file-header key info parsed from avih/strl/strh/strf. */
s32 avi_show_info(struct aic_parser *parser)
{
    int i;
    int64_t max_duration = 0;
    struct aic_avi_parser *c = (struct aic_avi_parser *)parser;

    if (c == NULL)
        return -1;

    printf("===================== AVI header info ======================\n");
    printf("File size : %"PRId64" B\n", (int64_t)c->avi_c.fsize);
    printf("Format    : %s, index_loaded %d\n",
        c->avi_c.is_odml ? "OpenDML(AVI 2.0)" : "AVI 1.0", c->avi_c.index_loaded);
    printf("Streams   : %d\n", c->nb_streams);
    for (i = 0; i < c->nb_streams && i < AVI_MAX_TRACK_NUM; i++) {
        struct avi_stream_ctx *st = c->streams[i];

        if (st == NULL)
            continue;
        if (st->codecpar.codec_type == MPP_MEDIA_TYPE_VIDEO) {
            printf("  [Stream %d] Video: %d x %d, codec %s(%d), frames %"PRId64", extradata %d\n",
                st->index, st->codecpar.width, st->codecpar.height,
                aic_codec_get_name(st->codecpar.codec_id), st->codecpar.codec_id,
                st->nb_frames, st->codecpar.extradata_size);
        } else if (st->codecpar.codec_type == MPP_MEDIA_TYPE_AUDIO) {
            printf("  [Stream %d] Audio: codec %s(%d), %d ch, %d bits, %d Hz, track_id %d\n",
                st->index, aic_codec_get_name(st->codecpar.codec_id),
                st->codecpar.codec_id, st->codecpar.channels,
                st->codecpar.bits_per_coded_sample, st->codecpar.sample_rate,
                st->codecpar.audio_track_id);
        } else {
            printf("  [Stream %d] Other: type %d\n", st->index, st->codecpar.codec_type);
        }

        if (st->duration > max_duration)
            max_duration = st->duration;
    }
    printf("Duration  : %02d:%02d:%02d (longest stream)\n", AIC_DURATION_HMS(max_duration));
    printf("============================================================\n");
    return 0;
}

s32 avi_seek(struct aic_parser *parser, s64 time)
{
    s32 ret = 0;
    struct aic_avi_parser *avi_parse_parser = (struct aic_avi_parser *)parser;
    ret = avi_seek_packet(avi_parse_parser, time);
    return ret;
}

s32 avi_parse_init(struct aic_parser *parser)
{
    struct aic_avi_parser *avi_parse_parser = (struct aic_avi_parser *)parser;

    if (avi_read_header(avi_parse_parser) < 0) {
        loge("avi_parse open failed");
        return -1;
    }

    return 0;
}

s32 avi_parse_destroy(struct aic_parser *parser)
{
    struct aic_avi_parser *avi_parser = (struct aic_avi_parser *)parser;
    if (parser == NULL) {
        return -1;
    }

    avi_read_close(avi_parser);
    aic_stream_close(avi_parser->stream);
    mpp_free(avi_parser);
    return 0;
}

s32 aic_avi_parser_create(unsigned char *uri, struct aic_parser **parser)
{
    s32 ret = 0;
    struct aic_avi_parser *avi_parser = NULL;

    avi_parser =
        (struct aic_avi_parser *)mpp_alloc(sizeof(struct aic_avi_parser));
    if (avi_parser == NULL) {
        loge("mpp_alloc aic_parser failed!!!!!\n");
        ret = -1;
        goto exit;
    }
    memset(avi_parser, 0, sizeof(struct aic_avi_parser));

    if (aic_stream_open((char *)uri, &avi_parser->stream, O_RDONLY) < 0) {
        loge("stream open fail");
        ret = -1;
        goto exit;
    }

    avi_parser->base.get_media_info = avi_get_media_info;
    avi_parser->base.show_info = avi_show_info;
    avi_parser->base.peek = avi_peek;
    avi_parser->base.read = avi_read;
    avi_parser->base.control = NULL;
    avi_parser->base.destroy = avi_parse_destroy;
    avi_parser->base.seek = avi_seek;
    avi_parser->base.init = avi_parse_init;

    *parser = &avi_parser->base;

    return ret;

exit:
    if (avi_parser->stream) {
        aic_stream_close(avi_parser->stream);
    }
    if (avi_parser) {
        mpp_free(avi_parser);
    }
    return ret;
}
