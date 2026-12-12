/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 vld interface
 *
 */

#include <stdio.h>
#include "mp4_vars.h"
#include "mp4_getbits.h"
#include "mp4_vld.h"
#include "mp4_vlc9.h"
#include "mpp_log.h"

/* Table B-19 -- ESCL(a), LMAX values of intra macroblocks */
int vld_table_b19(int last, int run)
{
    if (!last) { /* LAST == 0 */
        if (run == 0) {
            return 27;
        } else if (run == 1) {
            return 10;
        } else if (run == 2) {
            return 5;
        } else if (run == 3) {
            return 4;
        } else if (run <= 7) {
            return 3;
        } else if (run <= 9) {
            return 2;
        } else if (run <= 14) {
            return 1;
        } else { /* illegal? */
            return 0;
        }
    } else { /* LAST == 1 */
        if (run == 0) {
            return 8;
        } else if (run == 1) {
            return 3;
        } else if (run <= 6) {
            return 2;
        } else if (run <= 20) {
            return 1;
        } else { /* illegal? */
            return 0;
        }
    }
}

/* Table B-20 -- ESCL(b), LMAX values of inter macroblocks */
int vld_table_b20(int last, int run)
{
    if (!last) { /* LAST == 0 */
        if (run == 0) {
            return 12;
        } else if (run == 1) {
            return 6;
        } else if (run == 2) {
            return 4;
        } else if (run <= 6) {
            return 3;
        } else if (run <= 10) {
            return 2;
        } else if (run <= 26) {
            return 1;
        } else { /* illegal? */
            return 0;
        }
    } else { /* LAST == 1 */
        if (run == 0) {
            return 3;
        } else if (run == 1) {
            return 2;
        } else if (run <= 40) {
            return 1;
        } else { /* illegal? */
            return 0;
        }
    }
}

/* Table B-21 -- ESCR(a), RMAX values of intra macroblocks */
int vld_table_b21(int last, int level)
{
    if (!last) { /* LAST == 0 */
        if (level == 1) {
            return 14;
        } else if (level == 2) {
            return 9;
        } else if (level == 3) {
            return 7;
        } else if (level == 4) {
            return 3;
        } else if (level == 5) {
            return 2;
        } else if (level <= 10) {
            return 1;
        } else if (level <= 27) {
            return 0;
        } else { /* illegal? */
            return 0;
        }
    } else { /* LAST == 1 */
        if (level == 1) {
            return 20;
        } else if (level == 2) {
            return 6;
        } else if (level == 3) {
            return 1;
        } else if (level <= 8) {
            return 0;
        } else { /* illegal? */
            return 0;
        }
    }
}

/* Table B-22 -- ESCR(b), RMAX values of inter macroblocks */
int vld_table_b22(int last, int level)
{
    if (!last) { /* LAST == 0 */
        if (level == 1) {
            return 26;
        } else if (level == 2) {
            return 10;
        } else if (level == 3) {
            return 6;
        } else if (level == 4) {
            return 2;
        } else if (level <= 6) {
            return 1;
        } else if (level <= 12) {
            return 0;
        } else { /* illegal? */
            return 0;
        }
    } else { /* LAST == 1 */
        if (level == 1) {
            return 40;
        } else if (level == 2) {
            return 1;
        } else if (level == 3) {
            return 0;
        } else { /* illegal? */
            return 0;
        }
    }
}

/*
 * The I2 (H.263 AIC) table is only used by vld_intra_aic_dct(); B-16/B-17
 * use the 9 bit primary tables in mp4_vlc9.h.  All of them take the 13 bit
 * lookahead (12 bit code plus the sign bit) and do not consume anything.
 */
static inline const tab_type *vld_table_i2(int code)
{
    const tab_type *tab;
    int idx = code >> 1;    /* the 12 bit code */

    if (idx >= 512) {
        tab = &(tableI2_1[(idx >> 5) - 16]);
    } else if (idx >= 128) {
        tab = &(tableI2_2[(idx >> 2) - 32]);
    } else if (idx >= 8) {
        tab = &(tableI2_3[idx - 8]);
    } else {
        /* invalid Huffman code */
        return NULL;
    }
    return tab;
}

event_t vld_rmg2_intra_dct(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;

    event_t event;
    vlc9_entry_t tab = 0;
    unsigned int code;
    // int lmax, rmax;

    code = mp4_show_bits(ld, 13);
    if (!mp4_vlc9_b17(code, &tab)) { /* bad code */
        event.run = event.level = event.last = -1;
        return event;
    }
    if (VLC9_VAL(tab) != ESCAPE) {
        event.run = (VLC9_VAL(tab) >> 4) & 255;
        event.level = VLC9_VAL(tab) & 15;
        event.last = (VLC9_VAL(tab) >> 12) & 1;
        event.level = mp4_level_sign(event.level,
                                     mp4_code_sign(ld, VLC9_LEN(tab), code));
    } else {
        /* this value is escaped*/
        mp4_flush_bits(ld, VLC9_LEN(tab));   /* consume the escape code */
        event.last = mp4_get_bits(ld, 1);
        event.run = mp4_get_bits(ld, 6);
        event.level = mp4_get_bits(ld, 8);
        if (event.level >= 128)
            event.level = event.level - 256;

        if (event.level == -128) {
            int t;
            t = mp4_get_bits(ld, 5);
            event.level = mp4_get_bits(ld, 6);
            event.level <<= 26;
            event.level >>= 21;
            event.level |= t & 0x1f;
        }

        if (event.level == 0 || event.level == 128) {
            loge("invalid level:%d", event.level);
        }
    }

    return event;
}

event_t vld_intra_aic_dct(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;

    event_t event;
    const tab_type *tab = NULL;
    unsigned int code;
    // int lmax, rmax;

    code = mp4_show_bits(ld, 13);
    tab = vld_table_i2(code);
    if (!tab) { /* bad code */
        event.run = event.level = event.last = -1;
        return event;
    }

    if (tab->val != ESCAPE) {
        event.run = (tab->val >> 6) & 63;
        event.level = tab->val & 63;
        event.last = (tab->val >> 12) & 1;
        event.level = mp4_level_sign(event.level,
                                     mp4_code_sign(ld, tab->len, code));
    } else {
        /* this value is escaped*/
        mp4_flush_bits(ld, tab->len);   /* consume the escape code */
        event.last = mp4_get_bits(ld, 1);
        event.run = mp4_get_bits(ld, 6);
        event.level = mp4_get_bits(ld, 8);
        if (event.level >= 128)
            event.level = event.level - 256;

        if (event.level == -128) {
            int t;
            t = mp4_get_bits(ld, 5);
            event.level = mp4_get_bits(ld, 6);
            event.level <<= 26;
            event.level >>= 21;
            event.level |= t & 0x1f;
        }

        if (event.level == 0 || event.level == 128) {
            loge("invalid level:%d", event.level);
        }
    }

    return event;
}

event_t vld_shv_dct(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;

    event_t event;
    vlc9_entry_t tab = 0;
    unsigned int code;

    code = mp4_show_bits(ld, 13);
    if (!mp4_vlc9_b17(code, &tab)) { /* bad code */
        event.run = event.level = event.last = -1;
        return event;
    }
    if (VLC9_VAL(tab) != ESCAPE) {
        event.run = (VLC9_VAL(tab) >> 4) & 255;
        event.level = VLC9_VAL(tab) & 15;
        event.last = (VLC9_VAL(tab) >> 12) & 1;
        event.level = mp4_level_sign(event.level,
                                     mp4_code_sign(ld, VLC9_LEN(tab), code));
    } else {
        /* this value is escaped - see para 7.4.1.3 */
        /* short_video_header == 1 */
        mp4_flush_bits(ld, VLC9_LEN(tab));   /* consume the escape code */
        event.last = mp4_get_bits(ld, 1);
        event.run = mp4_get_bits(ld, 6);
        event.level = mp4_get_bits(ld, 8);

        if (event.level >= 128)
            event.level = event.level - 256;

        if (event.level == 0 || event.level == 128) {
            loge("invalid level:%d", event.level);
        }
    }

    return event;
}

event_t vld_inter_mq_dct(mp4_stream_t *_ld)
{
    mp4_stream_t *ld = _ld;

    event_t event;
    vlc9_entry_t tab = 0;
    unsigned int code;
    //	int lmax, rmax;

    code = mp4_show_bits(ld, 13);
    if (!mp4_vlc9_b17(code, &tab)) { /* bad code */
        event.run = event.level = event.last = -1;
        return event;
    }
    if (VLC9_VAL(tab) != ESCAPE) {
        event.run = (VLC9_VAL(tab) >> 4) & 255;
        event.level = VLC9_VAL(tab) & 15;
        event.last = (VLC9_VAL(tab) >> 12) & 1;
        event.level = mp4_level_sign(event.level,
                                     mp4_code_sign(ld, VLC9_LEN(tab), code));
    } else {
        /* this value is escaped */
        mp4_flush_bits(ld, VLC9_LEN(tab));   /* consume the escape code */
        event.last = mp4_get_bits(ld, 1);
        event.run = mp4_get_bits(ld, 6);
        event.level = mp4_get_bits(ld, 8);
        if (event.level >= 128)
            event.level = event.level - 256;

        if (event.level == -128) {
            int t;
            t = mp4_get_bits(ld, 5);
            event.level = mp4_get_bits(ld, 6);
            event.level <<= 26;
            event.level >>= 21;
            event.level |= t & 0x1f;
        }
    }

    return event;
}

