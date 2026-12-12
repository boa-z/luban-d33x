/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_stream
 */

#ifndef __AIC_STREAM_H__
#define __AIC_STREAM_H__

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

#include "mpp_dec_type.h"
#include "mpp_log.h"

/**
 * @brief Stream read stopped at a discontinuity without returning any bytes.
 */
#define AIC_STREAM_DISCONTINUITY (-4096)


enum stream_command {
	STREAM_GET_LIVE_STATE = 0,
	STREAM_GET_LAST_HTTP_ERROR,
	STREAM_GET_MEASURED_BANDWIDTH,
};

struct aic_stream {
	/* read data */
	s64 (*read)(struct aic_stream *stream, void *buf, s64 len);
	/* write data */
	s64 (*write)(struct aic_stream *stream, void *buf, s64 len);
	/* return current file offset */
	s64 (*tell)(struct aic_stream *stream);
	/* close stream */
	s32 (*close)(struct aic_stream *stream);
	/* seek */
	s64 (*seek)(struct aic_stream *stream, s64 offset, s32 whence);
	/* get stream total size */
	s64 (*size)(struct aic_stream *stream);
	/* control the stream */
	s32 (*control)(struct aic_stream *stream, enum stream_command cmd, void *params);
};


#ifndef AIC_RB16
#   define AIC_RB16(x)                           \
    ((((const uint8_t*)(x))[0] << 8) |          \
      ((const uint8_t*)(x))[1])
#endif

#ifndef AIC_RL16
#   define AIC_RL16(x)                           \
    ((((const uint8_t*)(x))[1] << 8) |          \
      ((const uint8_t*)(x))[0])
#endif

#ifndef AIC_WL16
#   define AIC_WL16(p, val) do {                 \
        uint16_t d = (val);                     \
        ((uint8_t*)(p))[0] = (d);               \
        ((uint8_t*)(p))[1] = (d)>>8;            \
    } while(0)
#endif

#ifndef AIC_RB24
#   define AIC_RB24(x)                                \
    (((uint32_t)((const uint8_t*)(x))[0] << 16) |    \
               (((const uint8_t*)(x))[1] <<  8) |    \
                ((const uint8_t*)(x))[2])
#endif

#ifndef AIC_RB32
#   define AIC_RB32(x)                                \
    (((uint32_t)((const uint8_t*)(x))[0] << 24) |    \
               (((const uint8_t*)(x))[1] << 16) |    \
               (((const uint8_t*)(x))[2] <<  8) |    \
                ((const uint8_t*)(x))[3])
#endif

#ifndef AIC_RL32
#   define AIC_RL32(x)                                \
    (((uint32_t)((const uint8_t*)(x))[3] << 24) |    \
               (((const uint8_t*)(x))[2] << 16) |    \
               (((const uint8_t*)(x))[1] <<  8) |    \
                ((const uint8_t*)(x))[0])
#endif

#ifndef AIC_WL32
#   define AIC_WL32(p, val) do {                 \
        uint32_t d = (val);                     \
        ((uint8_t*)(p))[0] = (d);               \
        ((uint8_t*)(p))[1] = (d)>>8;            \
        ((uint8_t*)(p))[2] = (d)>>16;           \
        ((uint8_t*)(p))[3] = (d)>>24;           \
    } while(0)
#endif

#ifndef AIC_RB64
#   define AIC_RB64(x)                                   \
    (((uint64_t)((const uint8_t*)(x))[0] << 56) |       \
     ((uint64_t)((const uint8_t*)(x))[1] << 48) |       \
     ((uint64_t)((const uint8_t*)(x))[2] << 40) |       \
     ((uint64_t)((const uint8_t*)(x))[3] << 32) |       \
     ((uint64_t)((const uint8_t*)(x))[4] << 24) |       \
     ((uint64_t)((const uint8_t*)(x))[5] << 16) |       \
     ((uint64_t)((const uint8_t*)(x))[6] <<  8) |       \
      (uint64_t)((const uint8_t*)(x))[7])
#endif
#ifndef AIC_WB64
#   define AIC_WB64(p, val) do {                 \
        uint64_t d = (val);                     \
        ((uint8_t*)(p))[7] = (d);               \
        ((uint8_t*)(p))[6] = (d)>>8;            \
        ((uint8_t*)(p))[5] = (d)>>16;           \
        ((uint8_t*)(p))[4] = (d)>>24;           \
        ((uint8_t*)(p))[3] = (d)>>32;           \
        ((uint8_t*)(p))[2] = (d)>>40;           \
        ((uint8_t*)(p))[1] = (d)>>48;           \
        ((uint8_t*)(p))[0] = (d)>>56;           \
    } while(0)
#endif

static inline s64 aic_stream_read(struct aic_stream *stream, void *buf, s64 len)
{
	if (!stream || !stream->read) {
		loge("Invaid stream, read failed.");
		return -1;
	}
	return stream->read(stream, buf, len);
}

static inline s64 aic_stream_write(struct aic_stream *stream, void *buf, s64 len)
{
	if (!stream || !stream->write) {
		loge("Invaid stream, write failed.");
		return -1;
	}
	return stream->write(stream, buf, len);
}

static inline s64 aic_stream_seek(struct aic_stream *stream, s64 offset, s32 whence)
{
	if (!stream || !stream->seek) {
		loge("Invaid stream, seek failed.");
		return -1;
	}
	return stream->seek(stream, offset, whence);
}

static inline s64 aic_stream_tell(struct aic_stream *stream)
{
	if (!stream || !stream->tell) {
		loge("Invaid stream, tell failed.");
		return -1;
	}
	return stream->tell(stream);
}

static inline s64 aic_stream_size(struct aic_stream *stream)
{
	if (!stream || !stream->size) {
		loge("Invaid stream, get size failed.");
		return -1;
	}
	return stream->size(stream);
}

static inline s32 aic_stream_close(struct aic_stream *stream)
{
	if (!stream || !stream->close) {
		loge("Invaid stream, close failed.");
		return -1;
	}
	return stream->close(stream);
}

/* control is optional: a stream without it simply has nothing to configure */
static inline s32 aic_stream_control(struct aic_stream *stream,
				     enum stream_command cmd, void *params)
{
	if (!stream || !stream->control) {
		loge("Invaid stream, control failed.");
		return -1;
	}
	return stream->control(stream, cmd, params);
}

s32 aic_stream_open(char *uri, struct aic_stream **stream, int flags);



int aic_stream_skip(struct aic_stream* s, int len);
void aic_stream_w8(struct aic_stream* s, int b);
void aic_stream_wl64(struct aic_stream* s, uint64_t val);
void aic_stream_wb64(struct aic_stream* s, uint64_t val);
void aic_stream_wl32(struct aic_stream* s, unsigned int val);
void aic_stream_wb32(struct aic_stream* s, unsigned int val);
void aic_stream_wl24(struct aic_stream* s, unsigned int val);
void aic_stream_wb24(struct aic_stream* s, unsigned int val);
void aic_stream_wl16(struct aic_stream* s, unsigned int val);
void aic_stream_wb16(struct aic_stream* s, unsigned int val);

int          aic_stream_r8  (struct aic_stream* s);
unsigned int aic_stream_rl16(struct aic_stream* s);
unsigned int aic_stream_rl24(struct aic_stream* s);
unsigned int aic_stream_rl32(struct aic_stream* s);
uint64_t     aic_stream_rl64(struct aic_stream* s);
unsigned int aic_stream_rb16(struct aic_stream* s);
unsigned int aic_stream_rb24(struct aic_stream* s);
unsigned int aic_stream_rb32(struct aic_stream* s);
uint64_t     aic_stream_rb64(struct aic_stream* s);
#ifdef __cplusplus
#if __cplusplus
}
#endif
#endif /* End of #ifdef __cplusplus */


#endif



