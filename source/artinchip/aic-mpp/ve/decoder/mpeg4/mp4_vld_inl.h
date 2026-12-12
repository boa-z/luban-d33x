/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jianye.liang@artinchip.com>
 *  Desc: MPEG4 coefficient VLD on the local bit reader
 *
 */

#ifndef _MP4_VLD_INL_H_
#define _MP4_VLD_INL_H_

#include "mp4_vars.h"
#include "mp4_tables.h"
#include "mp4_getbits.h"
#include "mp4_vld.h"
#include "mp4_vlc9.h"

/* the helpers the escape paths need, kept out of line in mp4_vld.c */
int vld_table_b19(int last, int run);
int vld_table_b20(int last, int run);
int vld_table_b21(int last, int level);
int vld_table_b22(int last, int level);

/*
 * The reader primitives (mp4_cache_show/skip/get/code_sign) live in
 * mp4_getbits.h.  mp4_cache_t is opened from mp4_stream_t once per
 * macroblock (or per block in the data partitioning path) and closed after
 * the block loop; see mp4_cache_open/close.
 */

/*
 * One AC/intra coefficient, the plain MPEG-4 variant (B-16).  The reader
 * state is in locals, so this is the only implementation of the hot path.
 */
static inline event_t mp4_vld_intra_ll(mp4_cache_t *r)
{
	event_t event;
	vlc9_entry_t tab = 0;
	unsigned int code;
	int lmax, rmax;

	code = mp4_cache_show(r, 13);
	if (!mp4_vlc9_b16(code, &tab)) {	/* bad code */
		event.run = event.level = event.last = -1;
		return event;
	}

	if (VLC9_VAL(tab) != ESCAPE) {
		event.run = (VLC9_VAL(tab) >> 6) & 63;
		event.level = mp4_level_sign(VLC9_VAL(tab) & 63,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		return event;
	}

	/* this value is escaped - see para 7.4.1.3 */
	mp4_cache_skip(r, VLC9_LEN(tab));	/* consume the escape code */
	switch (mp4_cache_show(r, 2)) {
	case 0x0: /* Type 1 */
	case 0x1: /* Type 1 */
	default:
		mp4_cache_skip(r, 1);
		code = mp4_cache_show(r, 13);
		if (!mp4_vlc9_b16(code, &tab)) {	/* bad code */
			event.run = event.level = event.last = -1;
			return event;
		}
		event.run = (VLC9_VAL(tab) >> 6) & 63;
		event.level = VLC9_VAL(tab) & 63;
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		lmax = vld_table_b19(event.last, event.run);	/* use table B-19 */
		event.level += lmax;
		event.level = mp4_level_sign(event.level,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		return event;
	case 0x2: /* Type 2 */
		mp4_cache_skip(r, 2);
		code = mp4_cache_show(r, 13);
		if (!mp4_vlc9_b16(code, &tab)) {	/* bad code */
			event.run = event.level = event.last = -1;
			return event;
		}
		event.run = (VLC9_VAL(tab) >> 6) & 63;
		event.level = VLC9_VAL(tab) & 63;
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		rmax = vld_table_b21(event.last, event.level);	/* use table B-21 */
		event.run = event.run + rmax + 1;
		event.level = mp4_level_sign(event.level,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		return event;
	case 0x3: /* Type 3 - fixed length codes */
		mp4_cache_skip(r, 2);
		event.last = mp4_cache_get(r, 1);
		event.run = mp4_cache_get(r, 6);	/* table B-18 */
		mp4_cache_get(r, 1);			/* marker bit */
		event.level = mp4_cache_get(r, 12);	/* table B-18 */
		/* sign extend level... */
		event.level = (event.level & 0x800) ? (event.level | (-1 ^ 0xfff)) : event.level;
		mp4_cache_get(r, 1);			/* marker bit */
		return event;
	}
}

/*
 * One inter coefficient: the plain MPEG-4 variant (B-17).  Note the
 * different table and run/level widths (run 8 bits, level 4 bits).
 */
static inline event_t mp4_vld_inter_ll(mp4_cache_t *r)
{
	event_t event;
	vlc9_entry_t tab = 0;
	unsigned int code;
	int lmax, rmax;

	code = mp4_cache_show(r, 13);
	if (!mp4_vlc9_b17(code, &tab)) {	/* bad code */
		event.run = event.level = event.last = -1;
		return event;
	}

	if (VLC9_VAL(tab) != ESCAPE) {
		event.run = (VLC9_VAL(tab) >> 4) & 255;
		event.level = mp4_level_sign(VLC9_VAL(tab) & 15,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		return event;
	}

	/* this value is escaped - see para 7.4.1.3 */
	mp4_cache_skip(r, VLC9_LEN(tab));	/* consume the escape code */
	switch (mp4_cache_show(r, 2)) {
	case 0x0: /* Type 1 */
	case 0x1: /* Type 1 */
	default:
		mp4_cache_skip(r, 1);
		code = mp4_cache_show(r, 13);
		if (!mp4_vlc9_b17(code, &tab)) {	/* bad code */
			event.run = event.level = event.last = -1;
			return event;
		}
		event.run = (VLC9_VAL(tab) >> 4) & 255;
		event.level = VLC9_VAL(tab) & 15;
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		lmax = vld_table_b20(event.last, event.run);	/* use table B-20 */
		event.level += lmax;
		event.level = mp4_level_sign(event.level,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		return event;
	case 0x2: /* Type 2 */
		mp4_cache_skip(r, 2);
		code = mp4_cache_show(r, 13);
		if (!mp4_vlc9_b17(code, &tab)) {	/* bad code */
			event.run = event.level = event.last = -1;
			return event;
		}
		event.run = (VLC9_VAL(tab) >> 4) & 255;
		event.level = VLC9_VAL(tab) & 15;
		event.last = (VLC9_VAL(tab) >> 12) & 1;
		rmax = vld_table_b22(event.last, event.level);	/* use table B-22 */
		event.run = event.run + rmax + 1;
		event.level = mp4_level_sign(event.level,
					     mp4_cache_code_sign(r, VLC9_LEN(tab), code));
		return event;
	case 0x3: /* Type 3 - fixed length codes */
		mp4_cache_skip(r, 2);
		event.last = mp4_cache_get(r, 1);
		event.run = mp4_cache_get(r, 6);	/* table B-18 */
		mp4_cache_get(r, 1);			/* marker bit */
		event.level = mp4_cache_get(r, 12);	/* table B-18 */
		/* sign extend level... */
		event.level = (event.level & 0x800) ? (event.level | (-1 ^ 0xfff)) : event.level;
		mp4_cache_get(r, 1);			/* marker bit */
		return event;
	}
}

#endif /* _MP4_VLD_INL_H_ */
