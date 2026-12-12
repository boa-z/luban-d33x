/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 block interface
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp4_block.h"
#include "mp4_predict.h"
#include "mp4_tables.h"
#include "mp4_vars.h"
#include "mp4_vld.h"
#include "mp4_vld_r.h"
#include "mp4_vld_inl.h"
#include "mp4_vlc9.h"
#include "mp4_nz_mask.h"
#include "mp4_getbits.h"
#include "mpeg4_decoder.h"
#include "mpeg_register.h"


/*
 * dct_dc_size_luminance / dct_dc_size_chrominance as a 9 bit VLC table (see
 * mp4_vlc9.c), on the checked stream reader and on the cached VLD reader.
 */
static inline int dc_size_stream(mp4_stream_t *ld, int chroma)
{
    unsigned int code = mp4_show_bits(ld, 12);
    vlc9_entry_t tab = 0;

    if (!(chroma ? mp4_vlc9_dc_chr(code, &tab) : mp4_vlc9_dc_lum(code, &tab)))
        return 0;
    mp4_flush_bits(ld, VLC9_LEN(tab));
    return VLC9_VAL(tab);
}

static inline int dc_size_cache(mp4_cache_t *r, int chroma)
{
    unsigned int code = mp4_cache_show(r, 12);
    vlc9_entry_t tab = 0;

    if (!(chroma ? mp4_vlc9_dc_chr(code, &tab) : mp4_vlc9_dc_lum(code, &tab)))
        return 0;
    mp4_cache_skip(r, VLC9_LEN(tab));
    return VLC9_VAL(tab);
}

/* dct_dc_differential: sign + magnitude, sign extended without a branch */
static inline int dc_diff_value(unsigned int cache, unsigned int n)
{
    int sign = -(int)((cache >> 31) ^ 1);

    return (int)((((cache ^ (unsigned int)sign) >> (32 - n)) ^
                  (unsigned int)sign) - (unsigned int)sign);
}

static inline int dc_diff_stream(mp4_stream_t *ld, int dct_dc_size)
{
    unsigned int cache = mp4_show_bits(ld, dct_dc_size) << (32 - dct_dc_size);

    mp4_flush_bits(ld, dct_dc_size);
    return dc_diff_value(cache, (unsigned int)dct_dc_size);
}

static inline int dc_diff_cache(mp4_cache_t *r, int dct_dc_size)
{
    unsigned int cache = mp4_cache_show(r, dct_dc_size) << (32 - dct_dc_size);

    mp4_cache_skip(r, dct_dc_size);
    return dc_diff_value(cache, (unsigned int)dct_dc_size);
}

/* rb is the cached VLD reader when the inline path is active, else NULL */
static inline void decode_dc_coefficients(mp4_stream_t *ld, mp4_cache_t *rb,
                                          struct mp4_state *mp4_state, short *block, int block_num)
{
    if (!mp4_state->hdr.short_video_header) {
        mp4_state->hdr.dc_scaler = dc_scaler(mp4_state->hdr.quantizer, block_num); // calculate DC scaler
    }

    if (!mp4_state->hdr.data_partitioning) {
        clear_block(block); // clear_block

        if (!mp4_state->hdr.short_video_header) {
            if (mp4_state->hdr.use_intra_dc_vlc) {
                int dct_dc_size, dct_dc_diff;
                int chroma = (block_num >= 4);

                dct_dc_size = rb ? dc_size_cache(rb, chroma)
                                 : dc_size_stream(ld, chroma);
                if (dct_dc_size != 0)
                    dct_dc_diff = rb ? dc_diff_cache(rb, dct_dc_size)
                                     : dc_diff_stream(ld, dct_dc_size);
                else
                    dct_dc_diff = 0;
                if (dct_dc_size > 8) {
                    if (rb)
                        mp4_cache_get(rb, 1);   // marker bit
                    else
                        mp4_get_bits1(ld);      // marker bit
                }

                block[0] = (short)dct_dc_diff;
            }
        } else if (!mp4_state->hdr.h263_aic) {
            block[0] = rb ? mp4_cache_get(rb, 8) : mp4_get_bits(ld, 8);
            if (block[0] == 128)
                return;

            if (block[0] == 255) {
                block[0] = 128;
            }
            block[0] *= 8;
        }
    }
}

static inline void set_prediction_directions(mp4_stream_t *ld, struct mp4_state *mp4_state, short *block, int block_num)
{
    // Mask the prediciton direction when short header
    if (!mp4_state->hdr.short_video_header) {
        if (!mp4_state->hdr.use_intra_dc_vlc)
            set_prediction_direction(mp4_state, block_num);
        else
            set_prediction_direction_intradc(mp4_state, block_num, &block[0]);
    } else if (mp4_state->hdr.h263_aic) {
        if (mp4_state->hdr.ac_pred_flag) {
            if (mp4_state->hdr.h263_aic_dir)
                mp4_state->coeff_pred.predict_dir = LEFT;
            else
                mp4_state->coeff_pred.predict_dir = TOP;
        } else {
            mp4_state->coeff_pred.predict_dir = NONE;
        }
    }
}

static inline int process_coded_data(mp4_stream_t *ld, mp4_cache_t *rb,
                                     struct mp4_state *mp4_state, short *block, int block_num, int coded)
{
    unsigned long long nz = 0; // positions this loop decodes
    unsigned char nz_cnt = 0;

    if (coded) {
        const unsigned int *zigzag; // zigzag scan dir
        int i; // first AC coefficient position
        event_t event;

        if (mp4_state->hdr.ac_pred_flag == 1) {
            zigzag = (mp4_state->coeff_pred.predict_dir == TOP) ? alternate_horizontal_scan : alternate_vertical_scan;
        } else {
            zigzag = zig_zag_scan;
        }

        if ((mp4_state->hdr.interlaced) && (mp4_state->hdr.alternate_vertical_scan_flag))
            zigzag = alternate_vertical_scan;

        // default value (no use intra ac vld for dc value) is 1
        i = (mp4_state->hdr.short_video_header ? 1 : mp4_state->hdr.use_intra_dc_vlc ? 1 : 0);
        if (mp4_state->hdr.h263_aic)
            i = 0;
        if (mp4_state->vld_inline) {
            /* same loop, but the reader state lives in locals and the VLD is
             * inlined: see mp4_vld_inl.h.  rb is opened by the caller (once
             * per macroblock in the normal path). */
            int bad = 0;

            do {// event vld
                event = mp4_vld_intra_ll(rb);
                if (event.run == -1) {
                    bad = 1;
                    break;
                }

                i += event.run;

                if (i >= 64) {
                    bad = 1;
                    break;
                }

                block[zigzag[i]] = (short)event.level;
                nz |= 1ULL << zigzag[i];
                nz_cnt++;
                i++;
            } while (!event.last);
            if (bad)
                return 0;
        } else {
            do {// event vld
                event = mp4_state->vld_intra_fun(ld);
                if (event.run == -1)
                    return 0;

                i += event.run;

                if (i >= 64)
                    return 0;

                block[zigzag[i]] = (short)event.level;
                nz |= 1ULL << zigzag[i];
                nz_cnt++;
                i++;
            } while (!event.last);
        }
    }

    /* the emitters walk the mask instead of scanning the 64 positions; the bits
     * of the DC and of the AC prediction row/column are already in there, the
     * caller set them */
    mp4_state->nz_mask[block_num] |= nz;
    mp4_state->nz_count[block_num] += nz_cnt;

    return 1;
}

static inline void perform_dc_prediction(struct mp4_state *mp4_state, short *block, int block_num)
{
    // 2. DC prediction
    if ((!mp4_state->hdr.use_intra_dc_vlc) && (!mp4_state->hdr.short_video_header)) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(mp4_state->ctx->fp_mb_coeff, " intra mb & short_video_header=0, need DC pred\n");
#endif
        dc_recon(mp4_state, block_num, &block[0]);
    }
}

static inline void perform_ac_prediction(struct mp4_state *mp4_state, short *block, int block_num)
{
    // 3. AC prediction
    if (!mp4_state->hdr.short_video_header) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(mp4_state->ctx->fp_mb_coeff, " intra mb & short_video_header=0, need AC pred\n");
#endif
        mp4_state->hdr.intrablock_rescaled = ac_rescaling(mp4_state, block_num, &block[0]);
        if (!mp4_state->hdr.intrablock_rescaled) {
            ac_recon(mp4_state, block_num, &block[0]);
        }
        ac_store(mp4_state, block_num, &block[0]);
    }
    MPEG_TS_BLK_ACC(&mp4_state->ctx->tstat, MPEG_TS_BLK_PRED);
}

static inline void store_mb_coefficients(struct mp4_state *mp4_state, short *block, int block_num)
{
    // store mb coeffs to mpeg_coef_matrix
    int dc_tmp = block[0];
    if (!mp4_state->hdr.short_video_header) {
        // DC coeff should
        block[0] = mp4_state->ctx->intra_dc_coeff;
    }
    /* the DC and the AC prediction have run, the block is final */
    mp4_state->nz_mask[block_num] = mp4_nz_intra_narrow(block, mp4_state->nz_mask[block_num]);
    if (mp4_state->mb_cfg_early)
        mpeg_emit_mb_coeff(mp4_state, block, block_num);	// values are final here
    else
        mpeg_save_mb_coeff(mp4_state, block, block_num);
    if (!mp4_state->hdr.short_video_header) {
        block[0] = dc_tmp;
    }

#ifdef MPEG4_DUMP_ENABLE
    char pred_dir_name[4][8] = {"left", "top", "none", "both"};
    fprintf(mp4_state->ctx->fp_mb_coeff, "===> after DC/AC pred, ac_pred_flag: %d, predict_dir: %s\n", mp4_state->hdr.ac_pred_flag,
            pred_dir_name[mp4_state->coeff_pred.predict_dir]);
#endif
}

int block_intra(mp4_stream_t *_ld, mp4_cache_t *__restrict _rb, struct mp4_state *_mp4_state,
                short *block, int block_num, int coded)
{
    struct mp4_state *mp4_state = _mp4_state;
    mp4_stream_t *ld = _ld;
    mp4_cache_t local = _rb ? *_rb : (mp4_cache_t){0};
    mp4_cache_t *rb = NULL;

    /*
     * The macroblock loop opens the reader once.  Work on a local copy here
     * so the accumulator stays in registers for the whole block: the caller's
     * copy is behind a pointer this function cannot prove disjoint from the
     * coefficient writes.  The data partitioning and B picture paths pass
     * NULL and get a private reader converted from the stream.
     */
    if (mp4_state->vld_inline) {
        if (!_rb)
            mp4_cache_open(&local, ld);
        rb = &local;
    }

    // 1. decode DC/AC coeff
    decode_dc_coefficients(ld, rb, mp4_state, block, block_num);

    // Set prediction directions
    set_prediction_directions(ld, mp4_state, block, block_num);

    /* mask of the positions that can end up non zero, see MP4_NZ_INTRA_MASK */
    mp4_state->nz_mask[block_num] = MP4_NZ_INTRA_MASK;
    mp4_state->nz_count[block_num] = 1;

    // Process coded data
    if (!process_coded_data(ld, rb, mp4_state, block, block_num, coded)) {
        if (rb) {
            if (_rb)
                *_rb = local;
            else
                mp4_cache_close(&local, ld);
        }
        return 0;
    }
    if (rb) {
        if (_rb)
            *_rb = local;
        else
            mp4_cache_close(&local, ld);
    }
    MPEG_TS_BLK_ACC(&_mp4_state->ctx->tstat, MPEG_TS_BLK_VLD);
    MPEG_TS_BLK_COEF_INTRA(&_mp4_state->ctx->tstat, mp4_state, block_num);
    MPEG_TS_BLK_CNT(&_mp4_state->ctx->tstat);

#ifdef MPEG4_DUMP_ENABLE
    fprintf(_mp4_state->ctx->fp_mb_coeff, "===> before pred\n");
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 8; j++) {
            fprintf(_mp4_state->ctx->fp_mb_coeff, "%5d ", block[8 * i + j]);
        }
        fprintf(_mp4_state->ctx->fp_mb_coeff, "\n");
    }
#endif

    // 2. DC prediction
    perform_dc_prediction(mp4_state, block, block_num);

    // 3. AC prediction
    perform_ac_prediction(mp4_state, block, block_num);

    // Store coefficients
    store_mb_coefficients(mp4_state, block, block_num);
    MPEG_TS_BLK_ACC(&_mp4_state->ctx->tstat, MPEG_TS_BLK_SAVE);

    return 1;
}

/* Shared by the two AC readers of block_inter(): on the early path each
 * coefficient goes straight into the VE table, otherwise into the block. */
struct inter_ac_sink {
    const unsigned int *zigzag;
    int early;
    uint32_t *ptr;              /* early path */
    int len;                    /* early path */
    uint32_t base;              /* early path: access|write|block base address */
    short *coeff_block;         /* fill-in path */
    unsigned long long nz;
    unsigned char nz_cnt;
};


/* Store one (run, level) event; returns the next scan position, or -1 when
 * the event does not fit the block. */
static inline int inter_ac_put(struct inter_ac_sink *sink, event_t event, int i)
{
    if (event.run == -1)
        return -1;

    i += event.run;
    if (i >= 64)
        return -1;

    if (sink->early) {
        if (event.level)
            sink->ptr[sink->len++] = sink->base |
                TQ_COEFF_ADDR(sink->zigzag[i]) |
                ((unsigned int)event.level & 0xFFFF);
    } else {
        sink->coeff_block[sink->zigzag[i]] = event.level;
        sink->nz |= 1ULL << sink->zigzag[i];
        sink->nz_cnt++;
    }

    return i + 1;
}

/* The inlined reader keeps its state in 'rb' (see mp4_vld_inl.h), the table
 * driven one reads from the stream. */
static inline event_t inter_event_next(struct mp4_state *mp4_state, mp4_stream_t *ld,
                                       mp4_cache_t *rb)
{
    return rb ? mp4_vld_inter_ll(rb) : mp4_state->vld_inter_fun(ld);
}

int block_inter(reference_t *ref, mp4_stream_t *_ld, mp4_cache_t *__restrict _rb,
                struct mp4_state *_mp4_state, short block[64], int block_num, int coded)
{
    mp4_stream_t *ld = _ld;
    struct mp4_state *mp4_state = _mp4_state;
    event_t event;
    const unsigned int *zigzag = zig_zag_scan; // zigzag scan dir
    int i;
    short coeff_block[64];
    /* An inter block has no prediction, so its coefficients are final once
     * decoded (the VE does the inverse quant): on the early path each word goes
     * into the mb_cfg table as it is decoded -- no block buffer, no mask, no
     * second pass.  The words come out in decode order, and since every word
     * carries its address the table means the same.  Intra blocks cannot do
     * this, their DC/AC prediction changes the values. */
    int early = mp4_state->mb_cfg_early;
    struct inter_ac_sink sink = {
        .early = early,
    };
    mp4_cache_t local = _rb ? *_rb : (mp4_cache_t){0};
    mp4_cache_t *prb = NULL;
    int len0 = 0;

    if (early) {
        sink.ptr = ref->mb_cfg_info_list[mp4_state->hdr.mba].ptr;
        sink.len = ref->mb_cfg_info_list[mp4_state->hdr.mba].len;
        sink.base = TQ_COEFF_ACCESS | TQ_COEFF_WRITE |
                    TQ_COEFF_ADDR(64 * block_num);
        len0 = sink.len;	/* sink.len is the MB's running length, the stat wants the delta */
    } else {
        memset(coeff_block, 0, sizeof(coeff_block));
        sink.coeff_block = coeff_block;
    }

    if ((mp4_state->hdr.interlaced) && (mp4_state->hdr.alternate_vertical_scan_flag))
        zigzag = alternate_vertical_scan;
    sink.zigzag = zigzag;

#ifdef MPEG4_DUMP_ENABLE
    fprintf(ref->ctx->fp_mb_coeff, "block_inter, block num(%d), cbp: 0x%x\n", block_num, mp4_state->hdr.cbp);
#endif

    // parse AC coeff.  Same local copy as block_intra: the accumulator has
    // to stay in registers while the loop writes coefficients.
    i = 0;
    if (mp4_state->vld_inline) {
        if (!_rb)
            mp4_cache_open(&local, ld);
        prb = &local;
    }
    do {    // event vld
        event = inter_event_next(mp4_state, ld, prb);
        i = inter_ac_put(&sink, event, i);
    } while (i >= 0 && !event.last);
    if (prb) {
        if (_rb)
            *_rb = local;
        else
            mp4_cache_close(&local, ld);
    }
    if (i < 0)
        return 0;
    MPEG_TS_BLK_ACC(&ref->ctx->tstat, MPEG_TS_BLK_VLD);
    /* both counters come out of the loop: sink.len on the early path (words
     * written to this table), sink.nz_cnt otherwise */
    MPEG_TS_BLK_COEF(&ref->ctx->tstat, early ? sink.len - len0 : sink.nz_cnt);
    MPEG_TS_BLK_CNT(&ref->ctx->tstat);

    if (early) {
        ref->mb_cfg_info_list[mp4_state->hdr.mba].len = sink.len;
    } else {
        /* the emitters walk the mask, and for an inter block it is exact */
        mp4_state->nz_mask[block_num] = sink.nz;
        mp4_state->nz_count[block_num] = sink.nz_cnt;
        mpeg_save_mb_coeff(mp4_state, coeff_block, block_num);
    }
    MPEG_TS_BLK_ACC(&ref->ctx->tstat, MPEG_TS_BLK_SAVE);

    return 1;
}

int get_dc_size_lum(mp4_stream_t *_ld)
{
    return dc_size_stream(_ld, 0);
}

int get_dc_size_chr(mp4_stream_t *_ld)
{
    return dc_size_stream(_ld, 1);
}

int get_dc_diff(mp4_stream_t *_ld, int dct_dc_size)
{
    return dc_diff_stream(_ld, dct_dc_size);
}

int dc_scaler(int quant, int block_num)
{
    int type = (block_num < 4) ? 0 : 1;

    if (type == 0) {
        if (quant > 0 && quant < 5)
            return 8;
        else if (quant > 4 && quant < 9)
            return (2 * quant);
        else if (quant > 8 && quant < 25)
            return (quant + 8);
        else
            return (2 * quant - 16);
    } else {
        if (quant > 0 && quant < 5)
            return 8;
        else if (quant > 4 && quant < 25)
            return ((quant + 13) / 2);
        else
            return (quant - 6);
    }
}

void clear_block(short *psBlock)
{
  uint32_t* pu32_b;
  int i;

    pu32_b = (uint32_t *) psBlock;

  for (i = 0; i < 4; i++)
  {
    pu32_b[0] = pu32_b[1] = pu32_b[2] = pu32_b[3] =
		pu32_b[4] = pu32_b[5] = pu32_b[6] = pu32_b[7] = 0;
    pu32_b += 8; // 16 coeff zeroed
  }
}
