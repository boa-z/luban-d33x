/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  Desc: MPEG-4 VLC tables with a 9 bit primary index: coefficients
 *        (B-16/B-17), DC sizes (B-12/B-13) and MV data
 */

#ifndef _MP4_VLC9_H_
#define _MP4_VLC9_H_

#include <stdint.h>

/*
 * A table entry is one 32 bit word (val in the low 16 bits, the signed code
 * length in bits 16..23) so a lookup touches the table once.  The larger
 * tables are built from the original 12 bit tables at init time.
 *
 *   len  1..12 : direct entry, len is the code length in bits
 *   len  -1..-3: primary entry only, -len is the number of extra bits and
 *                val is the offset of the subtable in the *_sub array
 *   len  -8    : invalid prefix
 *
 * val holds the packed symbol: B-16/B-17 store last/run/level, the DC tables
 * the dct_dc_size, the MV table the mv data.  The coefficient lookups take a
 * 13 bit lookahead (12 bit code plus the sign bit); the sign is the bit right
 * after the code, so one flush(len + 1) consumes both.
 */

#define VLC9_BITS		9
#define VLC9_PRIMARY_SIZE	(1 << VLC9_BITS)
#define VLC9_SUB_MAX		128
#define VLC9_INVALID		(-8)

typedef uint32_t vlc9_entry_t;

#define VLC9_VAL(e)		((int)(int16_t)((e) & 0xFFFFu))
#define VLC9_LEN(e)		((int)(int8_t)(((e) >> 16) & 0xFFu))
#define VLC9_ENTRY(val, len)	((uint32_t)(uint16_t)(val) | \
				 ((uint32_t)(uint8_t)(len) << 16))

extern vlc9_entry_t b16_vlc9_primary[VLC9_PRIMARY_SIZE];
extern vlc9_entry_t b16_vlc9_sub[VLC9_SUB_MAX];
extern vlc9_entry_t b17_vlc9_primary[VLC9_PRIMARY_SIZE];
extern vlc9_entry_t b17_vlc9_sub[VLC9_SUB_MAX];

/* dct_dc_size_luminance / dct_dc_size_chrominance (Tables B-12/B-13):
 * val is the size (0..12), no sign bit follows */
extern vlc9_entry_t dc_lum_vlc9_primary[VLC9_PRIMARY_SIZE];
extern vlc9_entry_t dc_lum_vlc9_sub[VLC9_SUB_MAX];
extern vlc9_entry_t dc_chr_vlc9_primary[VLC9_PRIMARY_SIZE];
extern vlc9_entry_t dc_chr_vlc9_sub[VLC9_SUB_MAX];

/* mv data (Table 7-20): val is the signed mv data, the first bit of the code
 * (1 = zero) is not part of the 12 bit window */
extern vlc9_entry_t mv_vlc9_primary[VLC9_PRIMARY_SIZE];
extern vlc9_entry_t mv_vlc9_sub[VLC9_SUB_MAX];

/* build the tables once; safe to call from every picture setup */
void mp4_vlc9_init(void);

/*
 * code12 is the next 12 bits of the stream.  The longest code is 12 bits, so
 * that is enough for every table.  Returns 1 and stores the entry in *out,
 * or 0 for an invalid prefix.
 */
static inline int mp4_vlc9_lookup(const vlc9_entry_t *primary,
                                  const vlc9_entry_t *sub,
                                  unsigned int code12, vlc9_entry_t *out)
{
    vlc9_entry_t e = primary[code12 >> 3];
    int len = VLC9_LEN(e);
    int extra, idx;

    if (len >= 0) {
        *out = e;
        return 1;
    }
    if (len == VLC9_INVALID)
        return 0;

    extra = -len;
    idx = (int)((code12 >> (3 - extra)) & ((1u << extra) - 1));
    e = sub[VLC9_VAL(e) + idx];
    /* the DC/MV tables have holes after the longest primary entries */
    if (VLC9_LEN(e) == VLC9_INVALID)
        return 0;
    *out = e;
    return 1;
}

/* code13 is the 13 bit lookahead: 12 bit code plus the sign bit */
static inline int mp4_vlc9_b16(unsigned int code13, vlc9_entry_t *out)
{
    return mp4_vlc9_lookup(b16_vlc9_primary, b16_vlc9_sub, code13 >> 1, out);
}

static inline int mp4_vlc9_b17(unsigned int code13, vlc9_entry_t *out)
{
    return mp4_vlc9_lookup(b17_vlc9_primary, b17_vlc9_sub, code13 >> 1, out);
}

static inline int mp4_vlc9_dc_lum(unsigned int code12, vlc9_entry_t *out)
{
    return mp4_vlc9_lookup(dc_lum_vlc9_primary, dc_lum_vlc9_sub, code12, out);
}

static inline int mp4_vlc9_dc_chr(unsigned int code12, vlc9_entry_t *out)
{
    return mp4_vlc9_lookup(dc_chr_vlc9_primary, dc_chr_vlc9_sub, code12, out);
}

static inline int mp4_vlc9_mv(unsigned int code12, vlc9_entry_t *out)
{
    return mp4_vlc9_lookup(mv_vlc9_primary, mv_vlc9_sub, code12, out);
}

#endif /* _MP4_VLC9_H_ */
