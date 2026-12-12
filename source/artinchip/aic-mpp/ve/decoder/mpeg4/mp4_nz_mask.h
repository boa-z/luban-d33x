/*
 * Copyright (C) 2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jianye.liang@artinchip.com>
 *  Desc: the non zero mask of an intra block, for the coefficient emitters
 */

#ifndef _MP4_NZ_MASK_H_
#define _MP4_NZ_MASK_H_

/*
 * nz_mask bits an intra block starts from: the DC (bit 0) and the first row /
 * column (AC prediction adds to those positions whether or not they carry a
 * decoded coefficient).  A superset is enough: the emitters filter with the
 * block values, and the bits the AC loop decodes are added by it.
 */
#define MP4_NZ_INTRA_MASK	(0xFFULL | 0x0101010101010100ULL)

/*
 * Drop the candidates that stayed zero.  The block is final when this runs
 * (store_mb_coefficients, after the DC and the AC prediction), so the 15
 * positions above can be re-derived from the values; the emitter then walks the
 * 3-5 positions a block really has instead of ~20 candidates, most of which it
 * used to filter out again (measured: 75-85% of the old walk was filtered).
 *
 * Still a superset: everything outside the candidate set is kept as decoded,
 * and every candidate that is non zero keeps its bit, so the emitters (which
 * test the values) produce exactly the same words in the same order.  That is
 * the property Nz_mask.c checks on the host.
 */
static inline unsigned long long mp4_nz_intra_narrow(const short *block, unsigned long long mask)
{
    unsigned long long live = 0;
    int i;

    for (i = 0; i < 8; i++) {
        live |= (unsigned long long)(block[i] != 0) << i;		/* row 0 */
        live |= (unsigned long long)(block[i << 3] != 0) << (i << 3);	/* column 0 */
    }

    return (mask & ~MP4_NZ_INTRA_MASK) | live;
}

#endif /* _MP4_NZ_MASK_H_ */
