/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 mblock interface
 *
 */

#ifndef _MP4_MBLOCK_H_
#define _MP4_MBLOCK_H_

#include "mp4_vars.h"

extern const int gNewTAB_DQUANT_MQ[32][2];

void dump_mb_xy_for_trace(struct mp4_state * mp4_state);

int get_ssc(reference_t * ref);
int macroblock(reference_t * ref);
int macroblock_i_vop(reference_t * ref);
int macroblock_p_vop(reference_t * ref);
int get_gob_hdr(reference_t * ref,int gob_index);
void mark_packet_boundary (struct mp4_state * _mp4_state, int mbnum);
void interlaced_information_bvop(mp4_stream_t *ld, struct mp4_state *mp4_state);

#endif // _MP4_MBLOCK_H_
