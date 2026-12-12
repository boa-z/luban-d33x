/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 mblock util interface
 *
 */

#ifndef _MP4_MBLOCK_UTIL_H_
#define _MP4_MBLOCK_UTIL_H_

#include "mp4_vars.h"
#include "mp4_getbits.h"
#include "mp4_tables.h"
#include "mp4_vlc9.h"

static inline int get_mcbpc_i_vop(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;
    int code = mp4_show_bits(ld, 9);

    if (code < 8) {
        // Added the stuffing MB process
        mp4_flush_bits(ld, 9);
        return -1;
    }

    code >>= 3;
    if (code >= 32) {
        mp4_flush_bits(ld, 1);
        return 3;
    }

    mp4_flush_bits(ld, MCBPCtabIntra[code].len);
    return MCBPCtabIntra[code].val;
}

static inline int get_mcbpc_p_vop(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;
    int code = mp4_show_bits(ld, 9);

    if (code == 0)
        return -1;

    if (code >= 256) {
        mp4_flush_bits(ld, 1);
        return 0;
    }

    mp4_flush_bits(ld, MCBPCtabInter[code].len);
    return MCBPCtabInter[code].val;
}

static inline int get_cbpy(mp4_stream_t *_ld, int intraFlag)
{
    mp4_stream_t *ld = _ld;
    int cbpy;
    int code = mp4_show_bits(ld, 6);

    if (code < 2)
        return -1;

    if (code >= 48) {
        mp4_flush_bits(ld, 2);
        cbpy = 15;
    } else {
        mp4_flush_bits(ld, CBPYtab[code].len);
        cbpy = CBPYtab[code].val;
    }

    if (!intraFlag)
        cbpy = 15 - cbpy;

    return cbpy;
}

/* mv data (Table 7-20): the first bit (1 = zero) is part of the code */
static inline int get_mv_data(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;
    unsigned int code = mp4_show_bits(ld, 13);
    vlc9_entry_t tab = 0;

    if (code & 0x1000) {            /* first bit 1: differential is zero */
        mp4_flush_bits(ld, 1);
        return 0;
    }
    if (!mp4_vlc9_mv(code & 0xFFF, &tab)) {
        /* not a valid code; keep the reader moving like the old fallthrough */
        mp4_flush_bits(ld, 1);
        return 0;
    }

    mp4_flush_bits(ld, VLC9_LEN(tab));
    return VLC9_VAL(tab);
}

int set_mv(mp4_stream_t *_ld, struct mp4_state *_mp4_state, int mb_xpos, int mb_ypos, int block_num);

int set_mv_interlaced(mp4_stream_t *ld, struct mp4_state *mp4_state, int mb_xpos, int mb_ypos, int field);

/* H.263 (short video header) motion vector prediction, shared with B-VOPs */
motion_vector_t h263_find_pmv(struct mp4_state *mp4_state, int x, int y, int block, int mode);

#endif // _MP4_MBLOCK_UTIL_H_
