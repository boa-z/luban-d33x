/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 mp4_get_bits interface
 *
 */

#ifndef _MP4_GETBITS_H_
#define _MP4_GETBITS_H_

#include "mp4_vars.h"

void next_start_code(mp4_stream_t *_ld, struct mp4_state *_mp4_state);

#define _SWAP(a, b) (b = (((a)[0] << 24) | ((a)[1] << 16) | ((a)[2] << 8) | (a)[3]))

/*
 * The primitives below work on the bare reader state and do not check the
 * end of the stream.  The coefficient VLD (mp4_vld_inl.h) runs on a local
 * copy of mp4_bits_t; everything else goes through the mp4_stream_t
 * wrappers further down, which add the end-of-stream check.
 */

/* next n bits, 0 <= n <= 32; asking for no bits gives 0 */
static inline unsigned int mp4_bits_show(const mp4_bits_t *r, int n)
{
	unsigned long long w;
	unsigned int v;

	if (!n)
		return 0;

	w = ((unsigned long long)r->bit_a << 32) | r->bit_b;
	v = (unsigned int)(w >> (64 - r->bitcnt - n));

	return v & (0xFFFFFFFFu >> (32 - n));
}

/*
 * Advance by n bits.  No end-of-stream check: the packet ring keeps
 * PM_TAIL_PAD bytes after the last packet, so the 32 bit refill may read a
 * few bytes past the packet data.
 */
static inline void mp4_bits_flush(mp4_bits_t *r, int n)
{
	r->bitcnt += n;
	if (r->bitcnt >= 32) {
		r->bit_a = r->bit_b;
		_SWAP(r->rdptr, r->bit_b);
		r->rdptr += 4;
		r->bitcnt -= 32;
	}
}

static inline unsigned int mp4_bits_get(mp4_bits_t *r, int n)
{
	unsigned int v = mp4_bits_show(r, n);

	mp4_bits_flush(r, n);
	return v;
}

/* sign bit following a len bit VLC code; code is the 13 bit lookahead */
static inline int mp4_sign_bit(unsigned int code, int len)
{
	return (code >> (12 - len)) & 1;
}

/* consume the symbol just looked up plus its sign bit, return the sign */
static inline int mp4_bits_code_sign(mp4_bits_t *r, int len, unsigned int code)
{
	int sign = mp4_sign_bit(code, len);

	mp4_bits_flush(r, len + 1);
	return sign;
}

/* apply the sign bit (1 = negative) without a branch */
static inline int mp4_level_sign(int level, int sign)
{
	return (level ^ -sign) + sign;
}

/*
 * Reader for the coefficient VLD: a left aligned 64 bit accumulator.  show is
 * one shift with no mask, skip is one shift and a subtract, and the 32 bit
 * refill happens only when fewer than n bits are left.  The packet ring keeps
 * PM_TAIL_PAD bytes after the last packet, so a refill may read a few bytes
 * past the packet data.  mp4_cache_open/close convert to and from the
 * mp4_stream_t windows; do that once per macroblock, not per block.
 */
typedef struct {
	unsigned long long cache;	/* valid bits left aligned */
	const unsigned char *rdptr;	/* next word to refill from */
	const unsigned char *startptr;
	unsigned int valid;		/* number of valid bits in cache */
	unsigned int length;
} mp4_cache_t;

static inline void mp4_cache_refill(mp4_cache_t *r)
{
	unsigned int w;

	_SWAP(r->rdptr, w);
	r->cache |= (unsigned long long)w << (32 - r->valid);
	r->rdptr += 4;
	r->valid += 32;
}

/* next n bits, 0 <= n <= 32; asking for no bits gives 0 */
static inline unsigned int mp4_cache_show(mp4_cache_t *r, int n)
{
	if (!n)
		return 0;
	if ((unsigned int)n > r->valid)
		mp4_cache_refill(r);

	return (unsigned int)(r->cache >> (64 - n));
}

/* n must not exceed the bits a previous mp4_cache_show() made available */
static inline void mp4_cache_skip(mp4_cache_t *r, int n)
{
	r->cache <<= n;
	r->valid -= n;
}

static inline unsigned int mp4_cache_get(mp4_cache_t *r, int n)
{
	unsigned int v = mp4_cache_show(r, n);

	mp4_cache_skip(r, n);
	return v;
}

/* consume the symbol just looked up plus its sign bit, return the sign */
static inline int mp4_cache_code_sign(mp4_cache_t *r, int len, unsigned int code)
{
	int sign = mp4_sign_bit(code, len);

	mp4_cache_skip(r, len + 1);
	return sign;
}

/*
 * The eight bytes in the stream windows are already the 64 bits the
 * accumulator wants; open just shifts them into place.  close finds the bit
 * position from the accumulator state (pos = 8*bytes_read - valid) and loads
 * the stream windows back from there.
 */
static inline void mp4_cache_open(mp4_cache_t *r, const mp4_stream_t *ld)
{
	r->cache = ((unsigned long long)ld->bits.bit_a << 32 | ld->bits.bit_b)
		   << ld->bits.bitcnt;
	r->valid = 64 - ld->bits.bitcnt;
	r->rdptr = ld->bits.rdptr;
	r->startptr = ld->bits.startptr;
	r->length = ld->bits.length;
}

static inline void mp4_cache_close(const mp4_cache_t *r, mp4_stream_t *ld)
{
	unsigned long long pos = 8ULL * (r->rdptr - r->startptr) - r->valid;
	const unsigned char *p = r->startptr + (pos >> 3);

	_SWAP(p, ld->bits.bit_a);
	_SWAP(p + 4, ld->bits.bit_b);
	ld->bits.rdptr = p + 8;
	ld->bits.bitcnt = (int)(pos & 7);
}

static inline void mp4_init_bits(mp4_stream_t *_ld, const unsigned char *stream, int length)
{
	mp4_bits_t *r = &_ld->bits;

	r->bitcnt = 0;

	r->startptr = r->rdptr = stream;
	r->length = length;

	_SWAP(r->rdptr, r->bit_a);
	r->rdptr += 4;
	_SWAP(r->rdptr, r->bit_b);
	r->rdptr += 4;
}

/* advance by n bits */
static inline void mp4_flush_bits(mp4_stream_t *ld, int n)
{
	if ((ld->bits.rdptr - ld->bits.startptr) > ld->bits.length + 32)
		return;

	mp4_bits_flush(&ld->bits, n);
}

/* read n bits */
static inline unsigned int mp4_show_bits(const mp4_stream_t *ld, int n)
{
	return mp4_bits_show(&ld->bits, n);
}

/* consume the symbol just looked up plus its sign bit, return the sign */
static inline int mp4_code_sign(mp4_stream_t *ld, int len, unsigned int code)
{
	int sign = mp4_sign_bit(code, len);

	mp4_flush_bits(ld, len + 1);
	return sign;
}

// returns absolute bis position inside the stream
static inline unsigned int mp4_bit_pos(const mp4_stream_t *ld)
{
	return 8 * (ld->bits.rdptr - ld->bits.startptr) + ld->bits.bitcnt - 64;
}

static inline unsigned int mp4_get_bits(mp4_stream_t *ld, int n)
{
	unsigned int l = mp4_show_bits(ld, n);

	mp4_flush_bits(ld, n);
	return l;
}

static inline unsigned int mp4_get_bits1(mp4_stream_t *ld)
{
	unsigned int l = mp4_bits_show(&ld->bits, 1);

	mp4_flush_bits(ld, 1);
	return l;
}

#endif /* _MP4_GETBITS_H_ */
