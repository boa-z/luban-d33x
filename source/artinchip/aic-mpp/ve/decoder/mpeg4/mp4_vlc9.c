/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  Desc: build the 9 bit primary VLC tables (B-16/B-17, DC sizes B-12/B-13
 *        and MV data)
 */

#include <pthread.h>
#include "mp4_vars.h"
#include "mp4_tables.h"
#include "mp4_vlc9.h"

vlc9_entry_t b16_vlc9_primary[VLC9_PRIMARY_SIZE];
vlc9_entry_t b16_vlc9_sub[VLC9_SUB_MAX];
vlc9_entry_t b17_vlc9_primary[VLC9_PRIMARY_SIZE];
vlc9_entry_t b17_vlc9_sub[VLC9_SUB_MAX];
vlc9_entry_t dc_lum_vlc9_primary[VLC9_PRIMARY_SIZE];
vlc9_entry_t dc_lum_vlc9_sub[VLC9_SUB_MAX];
vlc9_entry_t dc_chr_vlc9_primary[VLC9_PRIMARY_SIZE];
vlc9_entry_t dc_chr_vlc9_sub[VLC9_SUB_MAX];
vlc9_entry_t mv_vlc9_primary[VLC9_PRIMARY_SIZE];
vlc9_entry_t mv_vlc9_sub[VLC9_SUB_MAX];

/* the 12 bit table selection, same ranges as the old VLD helpers */
static const tab_type *select_b16(unsigned int code12)
{
    if (code12 >= 512)
        return &tableB16_1[(code12 >> 5) - 16];
    if (code12 >= 128)
        return &tableB16_2[(code12 >> 2) - 32];
    if (code12 >= 8)
        return &tableB16_3[code12 - 8];
    return (const tab_type *)0;
}

static const tab_type *select_b17(unsigned int code12)
{
    if (code12 >= 512)
        return &tableB17_1[(code12 >> 5) - 16];
    if (code12 >= 128)
        return &tableB17_2[(code12 >> 2) - 32];
    if (code12 >= 8)
        return &tableB17_3[code12 - 8];
    return (const tab_type *)0;
}

struct vlc9_src {
    int val;
    int len;    /* length stored in the table (may include a prefix bit) */
    int depth;  /* length to size the subtable: bits of the 12 bit window */
};

typedef int (*vlc9_pick_fn)(unsigned int code12, struct vlc9_src *out);

/*
 * Expand one table into a 9 bit primary and a compact subtable.  A primary is
 * a direct entry only when every 12 bit suffix selects the same code and that
 * code ends inside the primary; otherwise the suffixes go to a subtable, where
 * a suffix with no code is stored as invalid.  The MV table has such holes
 * inside a primary (the all zero prefix is only partly used).
 */
static void build_table(vlc9_entry_t *primary, vlc9_entry_t *sub, vlc9_pick_fn pick)
{
    int sub_used = 0;
    int p;

    for (p = 0; p < VLC9_PRIMARY_SIZE; p++) {
        struct vlc9_src s[8] = {{0}};
        int ok[8];
        int all = 1, same = 1, maxlen = 0;
        int k, extra, nsub, j;

        for (k = 0; k < 8; k++) {
            ok[k] = pick(((unsigned int)p << 3) | (unsigned int)k, &s[k]);
            if (!ok[k]) {
                all = 0;
                continue;
            }
            if (s[k].depth > maxlen)
                maxlen = s[k].depth;
        }

        if (maxlen == 0) {
            primary[p] = VLC9_ENTRY(0, VLC9_INVALID);
            continue;
        }

        if (!ok[0])
            same = 0;
        for (k = 1; k < 8; k++) {
            if (!ok[k] || s[k].val != s[0].val || s[k].len != s[0].len) {
                same = 0;
                break;
            }
        }
        if (all && same && maxlen <= VLC9_BITS) {
            primary[p] = VLC9_ENTRY(s[0].val, s[0].len);
            continue;
        }

        extra = maxlen > VLC9_BITS ? maxlen - VLC9_BITS : 3;
        nsub = 1 << extra;
        if (sub_used + nsub > VLC9_SUB_MAX) {
            /* cannot happen with the shipped tables; fail safe */
            primary[p] = VLC9_ENTRY(0, VLC9_INVALID);
            continue;
        }
        for (j = 0; j < nsub; j++) {
            unsigned int code12 = ((unsigned int)p << 3) |
                                  ((unsigned int)j << (3 - extra));
            struct vlc9_src sv = {0};

            if (pick(code12, &sv))
                sub[sub_used + j] = VLC9_ENTRY(sv.val, sv.len);
            else
                sub[sub_used + j] = VLC9_ENTRY(0, VLC9_INVALID);
        }
        primary[p] = VLC9_ENTRY(sub_used, -extra);
        sub_used += nsub;
    }
}

static int pick_b16(unsigned int code12, struct vlc9_src *out)
{
    const tab_type *t = select_b16(code12);

    if (!t)
        return 0;
    out->val = t->val;
    out->len = out->depth = t->len;
    return 1;
}

static int pick_b17(unsigned int code12, struct vlc9_src *out)
{
    const tab_type *t = select_b17(code12);

    if (!t)
        return 0;
    out->val = t->val;
    out->len = out->depth = t->len;
    return 1;
}

/* MPEG-4 Tables B-12/B-13: code and length of dct_dc_size 0..12 */
struct dc_vlc_spec {
    unsigned short code;
    unsigned char len;
};

static const struct dc_vlc_spec dc_lum_spec[13] = {
    {0x3, 3}, {0x3, 2}, {0x2, 2}, {0x2, 3}, {0x1, 3}, {0x1, 4}, {0x1, 5},
    {0x1, 6}, {0x1, 7}, {0x1, 8}, {0x1, 9}, {0x1, 10}, {0x1, 11},
};

static const struct dc_vlc_spec dc_chr_spec[13] = {
    {0x3, 2}, {0x2, 2}, {0x1, 2}, {0x1, 3}, {0x1, 4}, {0x1, 5}, {0x1, 6},
    {0x1, 7}, {0x1, 8}, {0x1, 9}, {0x1, 10}, {0x1, 11}, {0x1, 12},
};

/* index of the code matching the 12 bit prefix, -1 if there is none */
static int dc_match(const struct dc_vlc_spec *spec, unsigned int code12)
{
    int i;

    for (i = 0; i < 13; i++) {
        if (code12 >> (12 - spec[i].len) == spec[i].code)
            return i;
    }
    return -1;
}

static int pick_dc(const struct dc_vlc_spec *spec, unsigned int code12,
                   struct vlc9_src *out)
{
    int i = dc_match(spec, code12);

    if (i < 0)
        return 0;
    out->val = i;
    out->len = out->depth = spec[i].len;
    return 1;
}

static int pick_dc_lum(unsigned int code12, struct vlc9_src *out)
{
    return pick_dc(dc_lum_spec, code12, out);
}

static int pick_dc_chr(unsigned int code12, struct vlc9_src *out)
{
    return pick_dc(dc_chr_spec, code12, out);
}

/* MV data: the first stream bit (1 = zero) is consumed before this window */
static const tab_type *select_mv(unsigned int code12)
{
    if (code12 >= 512)
        return &MVtab0[(code12 >> 8) - 2];
    if (code12 >= 128)
        return &MVtab1[(code12 >> 2) - 32];
    if (code12 >= 4)
        return &MVtab2[code12 - 4];
    return (const tab_type *)0;
}

static int pick_mv(unsigned int code12, struct vlc9_src *out)
{
    const tab_type *t = select_mv(code12);

    if (!t)
        return 0;
    out->val = t->val;
    out->len = t->len + 1;      /* include the leading bit */
    out->depth = t->len;
    return 1;
}

static void vlc9_build(void)
{
    build_table(b16_vlc9_primary, b16_vlc9_sub, pick_b16);
    build_table(b17_vlc9_primary, b17_vlc9_sub, pick_b17);
    build_table(dc_lum_vlc9_primary, dc_lum_vlc9_sub, pick_dc_lum);
    build_table(dc_chr_vlc9_primary, dc_chr_vlc9_sub, pick_dc_chr);
    build_table(mv_vlc9_primary, mv_vlc9_sub, pick_mv);
}

void mp4_vlc9_init(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;

    pthread_once(&once, vlc9_build);
}
