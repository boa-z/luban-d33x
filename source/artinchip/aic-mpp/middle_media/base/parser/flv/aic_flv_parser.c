/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <che.jiang@artinchip.com>
 * Desc: flv file demuxer
 */

#define LOG_TAG "flv_parse"

#include <malloc.h>
#include <string.h>
#include <stddef.h>
#include <fcntl.h>
#include <inttypes.h>
#include "aic_flv_parser.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_dec_type.h"
#include "aic_stream.h"
#include "aic_parser.h"
#include "flv.h"

s32 flv_peek(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
    struct aic_flv_parser *flv_parse_parser = (struct aic_flv_parser *)parser;

    return flv_peek_packet(flv_parse_parser, pkt);
}

s32 flv_read(struct aic_parser *parser, struct aic_parser_packet *pkt)
{
    struct aic_flv_parser *flv_parse_parser = (struct aic_flv_parser *)parser;

    return flv_read_packet(flv_parse_parser, pkt);
}


s32 flv_get_media_info(struct aic_parser *parser,
                       struct aic_parser_av_media_info *media)
{
    struct aic_flv_parser *c = (struct aic_flv_parser *)parser;
    struct aic_av_audio_stream *audio_stream;
    int64_t duration = 0;
    int i;

    media->audio_track_count = 0;
    for (i = 0; i < c->nb_streams; i++) {
        struct flv_stream_ctx *st = c->streams[i];
        if (st->codecpar.codec_type == MPP_MEDIA_TYPE_VIDEO) {
            media->has_video = 1;
            if (st->codecpar.codec_id == CODEC_ID_H264)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_H264;
            else if (st->codecpar.codec_id == CODEC_ID_MJPEG)
                media->video_stream.codec_type = MPP_CODEC_VIDEO_DECODER_MJPEG;
            else
                media->video_stream.codec_type = -1;

            media->video_stream.width = st->codecpar.width;
            media->video_stream.height = st->codecpar.height;
            if (st->codecpar.extradata_size > 0) {
                media->video_stream.extra_data_size =
                    st->codecpar.extradata_size;
                media->video_stream.extra_data = st->codecpar.extradata;
            }
            st->duration = c->duration;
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
            st->duration = c->duration;
            media->audio_track_count++;
        } else {
            loge("unknown stream(%d) type: %d", i, st->codecpar.codec_type);
        }

        if (st->duration > duration)
            duration = st->duration;
    }

    if (c->live_stream) {
        media->file_size = -1;
        media->seek_able = 0;
        media->duration = -1;
    } else {
        media->file_size = aic_stream_size(c->stream);
        media->seek_able = 1;
        media->duration = duration;
    }

    return 0;
}

/* Dump FLV file-header key info parsed from FLV header / onMetaData. */
s32 flv_show_info(struct aic_parser *parser)
{
    int i;
    int64_t max_duration = 0;
    struct aic_flv_parser *c = (struct aic_flv_parser *)parser;

    if (c == NULL)
        return -1;

    printf("===================== FLV header info ======================\n");
    printf("Source    : %s\n", c->live_stream ? "live stream" : "local/VOD");
    printf("File size : %"PRId64" B\n",
        c->live_stream ? (int64_t)-1 : (int64_t)aic_stream_size(c->stream));
    printf("Streams   : %d\n", c->nb_streams);
    for (i = 0; i < c->nb_streams && i < FLV_MAX_TRACK_NUM; i++) {
        struct flv_stream_ctx *st = c->streams[i];

        if (st == NULL)
            continue;
        if (st->codecpar.codec_type == MPP_MEDIA_TYPE_VIDEO) {
            printf("  [Stream %d] Video: %d x %d, codec %s(%d), extradata %d\n",
                st->index, st->codecpar.width, st->codecpar.height,
                aic_codec_get_name(st->codecpar.codec_id), st->codecpar.codec_id,
                st->codecpar.extradata_size);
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
    if (c->live_stream)
        printf("Duration  : live stream\n");
    else
        printf("Duration  : %02d:%02d:%02d\n", AIC_DURATION_HMS(max_duration));
    printf("============================================================\n");
    return 0;
}

s32 flv_seek(struct aic_parser *parser, s64 time)
{
    s32 ret = 0;
    struct aic_flv_parser *flv_parse_parser = (struct aic_flv_parser *)parser;

    if (flv_parse_parser->live_stream) {
        logi("flv stream is live, seek is not supported");
        return -1;
    }

    ret = flv_seek_packet(flv_parse_parser, time);
    return ret;
}

s32 flv_init(struct aic_parser *parser)
{
    struct aic_flv_parser *flv_parse_parser = (struct aic_flv_parser *)parser;

    if (flv_read_header(flv_parse_parser) < 0) {
        loge("flv_parse open failed");
        return -1;
    }

    return 0;
}

s32 flv_destroy(struct aic_parser *parser)
{
    struct aic_flv_parser *flv_parser = (struct aic_flv_parser *)parser;
    if (parser == NULL) {
        return -1;
    }

    flv_read_close(flv_parser);
    aic_stream_close(flv_parser->stream);
    mpp_free(flv_parser);
    return 0;
}

s32 aic_flv_parser_create(unsigned char *uri, struct aic_parser **parser)
{
    s32 ret = 0;
    struct aic_flv_parser *flv_parser = NULL;

    flv_parser =
        (struct aic_flv_parser *)mpp_alloc(sizeof(struct aic_flv_parser));
    if (flv_parser == NULL) {
        loge("mpp_alloc aic_parser failed!!!!!\n");
        ret = -1;
        goto exit;
    }
    memset(flv_parser, 0, sizeof(struct aic_flv_parser));

    if (aic_stream_open((char *)uri, &flv_parser->stream, O_RDONLY) < 0) {
        loge("stream open fail");
        ret = -1;
        goto exit;
    }

    aic_stream_control(flv_parser->stream, STREAM_GET_LIVE_STATE, &flv_parser->live_stream);

    flv_parser->base.get_media_info = flv_get_media_info;
    flv_parser->base.show_info = flv_show_info;
    flv_parser->base.peek = flv_peek;
    flv_parser->base.read = flv_read;
    flv_parser->base.control = NULL;
    flv_parser->base.destroy = flv_destroy;
    flv_parser->base.seek = flv_seek;
    flv_parser->base.init = flv_init;

    *parser = &flv_parser->base;

    return ret;

exit:
    if (flv_parser->stream) {
        aic_stream_close(flv_parser->stream);
    }
    if (flv_parser) {
        mpp_free(flv_parser);
    }
    return ret;
}
