/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: aic_muxer
 */

#ifndef __AIC_MUXER_H__
#define __AIC_MUXER_H__

#include "mpp_dec_type.h"
#include "aic_middle_media_common.h"
#include "aic_stream.h"
#include "mpp_log.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

struct aic_muxer {

	s32 (*destroy)(struct aic_muxer *muxer);

	s32 (*init)(struct aic_muxer *muxer,struct aic_av_media_info *info);

	s32 (*write_header)(struct aic_muxer *muxer);

	s32 (*write_packet)(struct aic_muxer *muxer, struct aic_av_packet *packet);

	s32 (*write_trailer)(struct aic_muxer *muxer);

};


static inline s32 aic_muxer_destroy(struct aic_muxer *muxer)
{
	if (!muxer || !muxer->destroy) {
		loge("Invaid muxer, destroy failed.");
		return -1;
	}
	return muxer->destroy(muxer);
}

static inline s32 aic_muxer_init(struct aic_muxer *muxer,
				 struct aic_av_media_info *info)
{
	if (!muxer || !muxer->init) {
		loge("Invaid muxer, init failed.");
		return -1;
	}
	return muxer->init(muxer, info);
}

static inline s32 aic_muxer_write_header(struct aic_muxer *muxer)
{
	if (!muxer || !muxer->write_header) {
		loge("Invaid muxer, write_header failed.");
		return -1;
	}
	return muxer->write_header(muxer);
}

static inline s32 aic_muxer_write_packet(struct aic_muxer *muxer,
					 struct aic_av_packet *packet)
{
	if (!muxer || !muxer->write_packet) {
		loge("Invaid muxer, write_packet failed.");
		return -1;
	}
	return muxer->write_packet(muxer, packet);
}

static inline s32 aic_muxer_write_trailer(struct aic_muxer *muxer)
{
	if (!muxer || !muxer->write_trailer) {
		loge("Invaid muxer, write_trailer failed.");
		return -1;
	}
	return muxer->write_trailer(muxer);
}

s32 aic_muxer_create(unsigned char *uri, struct aic_muxer **muxer, enum aic_muxer_type type);

#ifdef __cplusplus
}
#endif /* End of #ifdef __cplusplus */
#endif
