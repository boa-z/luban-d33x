/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 block interface
 *
 */

#ifndef _MP4_BLOCK_H_
#define _MP4_BLOCK_H_

#include "mp4_vars.h"
#include "mp4_getbits.h"

void clear_block(short *psBlock);

int block_intra(mp4_stream_t * _ld, mp4_cache_t * rb, struct mp4_state * _mp4_state, short * block, int block_num, int coded);
int block_inter(reference_t * ref, mp4_stream_t * ld, mp4_cache_t * rb, struct mp4_state * mp4_state, short block[64], int block_num, int coded);

int get_dc_size_lum(mp4_stream_t * _ld);
int get_dc_size_chr(mp4_stream_t * _ld);
int get_dc_diff(mp4_stream_t * _ld, int dct_dc_size);

int dc_scaler(int quantizer, int block_num);

#endif // _MP4_BLOCK_H_

