/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 picture interface
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp4_dpart.h"
#include "mp4_getbits.h"
#include "mp4_header.h"
#include "mp4_mblock.h"
#include "mp4_mblock_bvop.h"
#include "mp4_vars.h"
#include "mpeg_register.h"
#include "mpeg4_decoder.h"

/*
 * One macroblock of a B picture: the per macroblock clear, the parse and the
 * table write.  Shared with the video packet boundary filler, because a
 * macroblock the encoder did not transmit goes through the same parser - "not
 * coded" is derived from codedmap there and no bit is read for it.
 */
static inline void b_vop_parse_macroblock(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    int mb_decoded;

    MPEG_TS_MB_T0(&ref->ctx->tstat);
    /* 48 bytes instead of the 3KB matrix: every block rewrites its own
     * entries and config_mb_coeffs() follows nz_mask / nz_count */
    memset(mp4_state->nz_mask, 0, sizeof(mp4_state->nz_mask));
    memset(mp4_state->nz_count, 0, sizeof(mp4_state->nz_count));
    MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_CLEAR);

    // return 0 if derived_mb_type is stuffing
    mb_decoded = macroblock_b_vop(ref);
    MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_PARSE);

    if (mb_decoded) {
        mp4_set_mb_info(mp4_state);
        MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_TAB);

        mp4_state->hdr.mba++;
    } else {
        loge("stuffing mb, do not deal it");
    }
}

static inline int combined_motion_shape_texture(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    mp4_stream_t *ld = ref->ld;

    if ((mp4_state->hdr.prediction_type == P_VOP) || (mp4_state->hdr.prediction_type == S_VOP)) {
        if (mp4_state->hdr.prediction_type == S_VOP)
            if (mp4_state->hdr.sprite_usage != GMC_SPRITE) {
                loge("sprite_usage != GMC_SPRITE");
                return 0;
            }

        MPEG_TS_SET_TYPE(&ref->ctx->tstat,
                         MPEG_TS_TYPE_MPEG4_VOP(mp4_state->hdr.prediction_type));
        do {
            int mb_decoded;

            MPEG_TS_MB_T0(&ref->ctx->tstat);
            /* 48 bytes instead of the 3KB matrix: every block rewrites its own
             * entries and config_mb_coeffs() follows nz_mask / nz_count */
            memset(mp4_state->nz_mask, 0, sizeof(mp4_state->nz_mask));
            memset(mp4_state->nz_count, 0, sizeof(mp4_state->nz_count));
            MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_CLEAR);

            // return 0 if derived_mb_type is stuffing
            mb_decoded = macroblock_p_vop(ref);
            MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_PARSE);

            if (mb_decoded) {
                mp4_set_mb_info(mp4_state);
                MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_TAB);
                mp4_state->hdr.mba++;
            } else {
                loge("stuffing mb, do not deal it");
            }
        } while ((!check_sync_marker(ld)) && (mp4_state->hdr.resync_marker_disable || (next_bits_resync_marker(ld, mp4_state) != 1)) &&
                 (mp4_state->hdr.mba < mp4_state->hdr.mba_size));
    } else if (mp4_state->hdr.prediction_type == I_VOP) {
        MPEG_TS_SET_TYPE(&ref->ctx->tstat,
                         MPEG_TS_TYPE_MPEG4_VOP(mp4_state->hdr.prediction_type));
        do {
            int mb_decoded;

            MPEG_TS_MB_T0(&ref->ctx->tstat);
            /* 48 bytes instead of the 3KB matrix: every block rewrites its own
             * entries and config_mb_coeffs() follows nz_mask / nz_count */
            memset(mp4_state->nz_mask, 0, sizeof(mp4_state->nz_mask));
            memset(mp4_state->nz_count, 0, sizeof(mp4_state->nz_count));
            MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_CLEAR);

            // return 0 if derived_mb_type is stuffing
            mb_decoded = macroblock_i_vop(ref);
            MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_PARSE);

            if (mb_decoded) {
                mp4_set_mb_info(mp4_state);
                MPEG_TS_MB_ACC(&ref->ctx->tstat, MPEG_TS_MB_TAB);

                mp4_state->hdr.mba++;
            } else {
                loge("stuffing mb, do not deal it");
            }
        } while ((next_bits_byte_aligned(ld, 23, 0) != 0) && (next_bits_resync_marker(ld, mp4_state) != 1) &&
                 (mp4_state->hdr.mba < mp4_state->hdr.mba_size));
    } else { // B_VOP
        MPEG_TS_SET_TYPE(&ref->ctx->tstat,
                         MPEG_TS_TYPE_MPEG4_VOP(mp4_state->hdr.prediction_type));
        do {
            b_vop_parse_macroblock(ref);

        } while ( // Include processing NOT CODEC MB at the end of a packet
            ((next_bits_byte_aligned(ld, 23, 0) != 0) && (next_bits_resync_marker(ld, mp4_state) != 1) &&
             (mp4_state->hdr.mba < mp4_state->hdr.mba_size)) ||
            /* The trailing not coded macroblocks belong to this packet, but the
             * loop must not walk over a resync marker to reach them: that eats
             * the next packet's header and takes the rest of the picture with it
             * (the I and P loops stop at the marker, this one had no guard). */
            ((next_bits_resync_marker(ld, mp4_state) != 1) &&
             (mp4_state->codedmap[mp4_state->hdr.mb_ypos * mp4_state->codedmap_stride + mp4_state->hdr.mb_xpos] == 1) &&
             (mp4_state->hdr.old_prediction_type != S_VOP) && (mp4_state->hdr.mba < mp4_state->hdr.mba_size)));
    }

    return 1;
}

static inline int datapart_combined_motion_shape_texture(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    if (mp4_state->hdr.prediction_type == I_VOP) {
        return data_partitioned_i_vop(ref);
    } else if ((mp4_state->hdr.prediction_type == P_VOP) || (mp4_state->hdr.prediction_type == S_VOP)) {
        return data_partitioned_p_vop(ref);
    } else if (mp4_state->hdr.prediction_type == B_VOP) {
        return combined_motion_shape_texture(ref);
    }

    return 0; // quiet compiler
}



static inline void init_macroblock_params(struct mp4_state *mp4_state)
{
    mp4_state->hdr.mba = 0;
    mp4_state->hdr.macroblock_number = 0;
    mp4_state->hdr.mb_xpos = 0;
    mp4_state->hdr.mb_ypos = 0;
    mp4_state->hdr.packetnum = 0;
    mp4_state->hdr.gob_number = 0;
    mp4_state->hdr.mb_xsize = (mp4_state->hdr.width + 15) >> 4;
    mp4_state->hdr.mb_ysize = (mp4_state->hdr.height + 15) >> 4;
}

/*
 * The macroblocks a video packet skipped over: its header names the macroblock
 * the packet starts at, and everything between the previous packet and that
 * address was not transmitted.  On a B picture they are the "not coded" ones -
 * the co-located macroblock of the future reference is not coded either, so the
 * encoder drops the whole run and the decoder derives them from codedmap
 * (7.6.5), reading no bit for them at all.
 *
 * They still have to reach the mb_cfg table: without an entry for every address
 * the engine rejects the picture (decode error, status 0x21), which the address
 * counter alone does not give it.
 *
 * A macroblock that is *not* "not coded" stops the walk - the bits after it
 * belong to the packet whose header was just read.
 */
static inline void fill_skipped_b_macroblocks(reference_t *ref, int upto)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    while (mp4_state->hdr.mba < upto) {
        int mb_x = mp4_state->hdr.mb_xpos;
        int mb_y = mp4_state->hdr.mb_ypos;

        /* the exact condition macroblock_b_vop() uses to decide that the
         * macroblock has no data: anything else and it would read bits */
        if ((mp4_state->hdr.old_prediction_type == S_VOP) ||
            (mp4_state->codedmap[mb_y * mp4_state->codedmap_stride + mb_x] != 1)) {
            loge("mpeg4: skipped mb %d is not not-coded, stopping", mp4_state->hdr.mba);
            break;
        }

        /* a not coded macroblock has no coded blocks, and the header word is
         * built from this cbp (the descriptor takes it from codedmap) */
        mp4_state->hdr.cbp = 0;
        mp4_state->hdr.cbpb = 0;

        b_vop_parse_macroblock(ref);
    }
}

static inline void process_combined_motion_shape_texture(reference_t *ref, mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    combined_motion_shape_texture(ref);
    mp4_state->hdr.packetnum++;

    while ((next_bits_resync_marker(ld, mp4_state) == 1) && (mp4_state->hdr.mba < mp4_state->hdr.mba_size)) {
        if (get_packet_hdr(ld, mp4_state) != 0)
            return; // damaged packet header, stop at the end of this picture
        mark_packet_boundary(mp4_state, mp4_state->hdr.macroblock_number);

        /* The packet header names the macroblock the packet starts at, and the
         * macroblocks between the previous packet and it were not transmitted:
         * on a B picture they are put in the table here (see
         * fill_skipped_b_macroblocks()), on the others only the counter is put
         * back, which at least keeps the rest of the picture in its own MBs. */
        if (mp4_state->hdr.macroblock_number > mp4_state->hdr.mba &&
            mp4_state->hdr.macroblock_number <= mp4_state->hdr.mba_size) {
            if (mp4_state->hdr.prediction_type == B_VOP) {
                fill_skipped_b_macroblocks(ref, mp4_state->hdr.macroblock_number);
            } else {
                loge("mpeg4: packet at mb %d skipped %d macroblocks of a %s picture",
                     mp4_state->hdr.mba, mp4_state->hdr.macroblock_number - mp4_state->hdr.mba,
                     mp4_state->hdr.prediction_type == I_VOP ? "I" : "P");
            }

            mp4_state->hdr.mba = mp4_state->hdr.macroblock_number;
            mp4_state->hdr.mb_xpos = mp4_state->hdr.mba % mp4_state->mb_width;
            mp4_state->hdr.mb_ypos = mp4_state->hdr.mba / mp4_state->mb_width;
        }

        combined_motion_shape_texture(ref);
        mp4_state->hdr.packetnum++;
    }
}

static inline void process_data_partitioned_stream(reference_t *ref, mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    if (!datapart_combined_motion_shape_texture(ref)) {
        // there was an error: resynch!
        while ((next_bits_resync_marker(ld, mp4_state) != 1) &&
               (ld->bits.startptr + ld->bits.length > ld->bits.rdptr)) {
            mp4_get_bits1(ld);
        }
        mp4_state->error_flag = 1;
        mp4_state->hdr.mb_xpos = 0;
        mp4_state->hdr.mb_ypos = 0;
        mp4_state->hdr.mba = 0;

        // smart recover from the error here
        // ...
    } else {
        mp4_state->error_flag = 0;
    }
    mp4_state->hdr.packetnum++;

    while (next_bits_resync_marker(ld, mp4_state) == 1 && (mp4_state->hdr.mba < mp4_state->hdr.mba_size)) {
        if (get_packet_hdr(ld, mp4_state) != 0)
            return; // if the header is wrong the error can't be recovered

        // recover from the error, reset mb number references
        if (mp4_state->error_flag == 1) {
            mp4_state->hdr.mba = mp4_state->hdr.macroblock_number;
        } else if (mp4_state->hdr.macroblock_number != mp4_state->hdr.mba) {
            // wrong header? quick fix, hope it will not crash
            mp4_state->hdr.mba = mp4_state->hdr.macroblock_number;
        }
        mark_packet_boundary(mp4_state, mp4_state->hdr.macroblock_number);

        if (!datapart_combined_motion_shape_texture(ref)) {
            // there was an error: resynch!
            while ((next_bits_resync_marker(ld, mp4_state) != 1) && (ld->bits.startptr + ld->bits.length > ld->bits.rdptr)) {
                mp4_get_bits1(ld);
            }
            mp4_state->error_flag = 1;
            mp4_state->hdr.mb_xpos = 0;
            mp4_state->hdr.mb_ypos = 0;
            mp4_state->hdr.mba = 0;

            // smart recover from the error here
            // ...
        } else {
            mp4_state->error_flag = 0;
        }
        mp4_state->hdr.packetnum++;
    }
}

static inline void process_normal_video_format(reference_t *ref, mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    if (mp4_state->hdr.data_partitioning == 0) {
        process_combined_motion_shape_texture(ref, ld, mp4_state);
    } else {
        process_data_partitioned_stream(ref, ld, mp4_state);
    }
}

/*
 * TODO: a short video header (H.263 style) picture is not really parsed here.
 * Both branches below used to be a loop over the GOBs, but the GOB parser call
 * was lost at some point, so nothing advanced hdr.mba any more and the loop
 * condition `hdr.mba < hdr.mba_size` stayed true forever: the decode thread
 * hung on the first picture of such a stream.  The loop is gone for now and
 * only the single GOB edge setup it used to do survives, which keeps the
 * behaviour but not the intent.
 */
static inline void process_short_video_header(reference_t *ref, struct mp4_state *mp4_state)
{
    if (mp4_state->hdr.num_gobs_in_vop == 1)
        mp4_state->hdr.gob_edge.iabove = mp4_state->mb_width;
}

static inline int check_timestamp_error(mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    int pos = mp4_bit_pos(ld);
    pos -= 8 * ld->bits.length;
    if (pos < 0)
        pos = -pos;
    if (pos > 32) {
        if (mp4_state->test_timeinc >= 0) {
            mp4_state->test_timeinc--;
            mp4_state->hdr.time_increment_resolution = 1 << mp4_state->test_timeinc;
            // mp4_init_bits(ld, ld->bits.startptr, ld->bits.length);
            return -1;
        } else if (mp4_state->test_timeinc == -1) {
            mp4_state->hdr.time_increment_resolution = 15;
        }
    }
    return 0;
}

// Purpose: parse a Vop into the macroblock table; the frame is taken later
int get_mp4_picture(reference_t *ref)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;

    init_macroblock_params(mp4_state);

    /* the table goes into the buffer the in-flight job does not read */
    mb_cfg_begin_picture(ref);

    MPEG_TS_PARSE_BEGIN(&ref->ctx->tstat);   // macroblock parse starts

    if (!mp4_state->hdr.short_video_header) {
        process_normal_video_format(ref, ld, mp4_state);
    } else {
        process_short_video_header(ref, mp4_state);
    }

    if (check_timestamp_error(ld, mp4_state) != 0) {
        return -1;
    }

    MPEG_TS_PARSE_DONE(MPEG_TS_ST(ref->ctx));    // macroblock parse done

    mp4_state->test_timeinc = -2;

    return 0;
}

/* Purpose: hand the parsed Vop to the VE */
void submit_mp4_picture(reference_t *ref, int deferred)
{
    if (ve_mpeg4_submit(ref->ctx, deferred) == 0) {
        ref->ve_job.kicked_now = 1;
        if (!ref->ve_job.deferred)
            ve_mpeg4_complete(ref->ctx);
    } else {
        loge("mpeg4: picture not submitted, not displayed");
        ref->ve_job.kicked_now = 0;
    }

    MPEG_TS_POST(&ref->ctx->tstat);          // edge padding done
}

// Purpose: mark as NOT_VALID the macroblocks that are outside the video packet starting with mbnum
void mark_packet_boundary(struct mp4_state *_mp4_state, int mbnum)
{
    struct mp4_state *mp4_state = _mp4_state;
    int i;

    /* the modemap is indexed by mb_xpos/mb_ypos, a bogus address would write
     * past its last row */
    if (mbnum < 0 || mbnum >= mp4_state->hdr.mba_size)
        return;

    int mb_xpos = mbnum % mp4_state->hdr.mb_xsize;
    int mb_ypos = mbnum / mp4_state->hdr.mb_xsize;

    // [Ag] 020117 shouldn't be needed, causes a bug in MV prediction (vcon-ge16-L1.bits)
    if (mb_ypos != 0) {
        for (i = 0; i < mp4_state->hdr.mb_xsize + 1; i++) {
            //	mark the macroblock row on top of the video packet as not coded
            //	this will invalidate the previous prediction value
            mp4_state->modemap[(mb_ypos + 1 - 1) * mp4_state->modemap_stride + i] = NOT_VALID;
        }
    }

    if (mb_xpos != 0) {
        for (i = 0; i < mb_xpos + 1; i++) {
            // mark previous macroblocks of current row
            mp4_state->modemap[(mb_ypos + 1) * mp4_state->modemap_stride + i] = NOT_VALID;
        }
    }
    // Add re-sync processing for B-BOP
    mp4_state->mv_pfor[0].x = mp4_state->mv_pfor[0].y = 0;
    mp4_state->mv_pfor[1].x = mp4_state->mv_pfor[1].y = 0;
    mp4_state->mv_pback[0].x = mp4_state->mv_pback[0].y = 0;
    mp4_state->mv_pback[1].x = mp4_state->mv_pback[1].y = 0;

    // used in debug mode to know when to draw the packet boundary on the screen
}
