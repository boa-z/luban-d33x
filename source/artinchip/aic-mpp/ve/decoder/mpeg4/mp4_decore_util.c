/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 decoder util interface
 *
 */

#include "mp4_getbits.h"
#include "mp4_header.h"
#include "mp4_vars.h"
#include "mpeg4_decoder.h"

// return value: 1 restart decoding, 0 failure
int try_adjust_time_increment(mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    int pos = mp4_bit_pos(ld);

    pos -= 8 * ld->bits.length;
    if (pos < 0)
        pos = -pos;
    if (pos > 128) {
        if (mp4_state->test_timeinc >= 0) {
            mp4_state->test_timeinc--;
            mp4_state->hdr.time_increment_resolution = 1 << mp4_state->test_timeinc;
            // mp4_init_bits(ld, ld->bits.startptr, ld->bits.length);
            return 1;
        } else {
            if (mp4_state->test_timeinc == -1)
                mp4_state->hdr.time_increment_resolution = 15;
            return 0;
        }
    }

    return 0;
}

