/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 mblock interface
 *
 */

#include <string.h>
#include "mp4_header.h"

// #include "mp4_addblock.h"
#include "mp4_block.h"
#include "mp4_getbits.h"
#include "mp4_mblock.h"
#include "mp4_mblock_util.h"
#include "mp4_predict.h"
#include "mp4_recon.h"
#include "mp4_tables.h"
#include "mp4_vars.h"
#include "mpp_log.h"
#include "mpeg4_decoder.h"

const char mb_type_name[12][16] = {"inter", "inter_Q", "inter4v", "intra", "intraQ", "stuffing"};
static const int MBA_NumMBs[] = {47, 98, 395, 1583, 6335, 9215};
static const int MBA_FieldWidth[] = {6, 7, 9, 11, 13, 14};
// Annex T tables used in encoder too
const int gNewTAB_DQUANT_MQ[32][2] = {
    {0, 0},  // 0
    {2, 1},  // 1
    {-1, 1}, // 2
    {-1, 1}, // 3
    {-1, 1}, // 4
    {-1, 1}, // 5
    {-1, 1}, // 6
    {-1, 1}, // 7
    {-1, 1}, // 8
    {-1, 1}, // 9
    {-1, 1}, // 10
    {-2, 2}, // 11
    {-2, 2}, // 12
    {-2, 2}, // 13
    {-2, 2}, // 14
    {-2, 2}, // 15
    {-2, 2}, // 16
    {-2, 2}, // 17
    {-2, 2}, // 18
    {-2, 2}, // 19
    {-2, 2}, // 20
    {-3, 3}, // 21
    {-3, 3}, // 22
    {-3, 3}, // 23
    {-3, 3}, // 24
    {-3, 3}, // 25
    {-3, 3}, // 26
    {-3, 3}, // 27
    {-3, 3}, // 28
    {-3, 2}, // 29
    {-3, 1}, // 30
    {-3, -5} // 31
};


#include <stdarg.h>
#include <stdio.h>

static void interlaced_information(mp4_stream_t *ld, struct mp4_state *mp4_state);


void dump_mb_xy_for_trace(struct mp4_state *mp4_state)
{
#ifdef MPEG4_DUMP_ENABLE
    fprintf(mp4_state->ctx->fp_mb_coeff, "mb_pos: (x:%02x, y:%02x)\n", mp4_state->hdr.mb_xpos, mp4_state->hdr.mb_ypos);
    fprintf(mp4_state->ctx->fp_mb_info, "mb_pos: (x:%02x, y:%02x)\n", mp4_state->hdr.mb_xpos, mp4_state->hdr.mb_ypos);
    fprintf(mp4_state->ctx->fp_mb_cfg_data, "mb_pos: (x:%02x, y:%02x), dec_frame_num: %d\n", mp4_state->hdr.mb_xpos,
            mp4_state->hdr.mb_ypos, mp4_state->ctx->dec_frame_num);
#endif
}

// return 1 if succesfull
// return 0 on error or if derived_mb_type is stuffing
int macroblock_i_vop(reference_t *ref)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;

    int j;

    int intraFlag;

    mp4_state->mb_cfg_early = 0;	// stale flag from a stuffing/error macroblock

    MPEG_TS_PARSE_T0(&ref->ctx->tstat);

    dump_mb_xy_for_trace(mp4_state);

    // 1. decode macroblock header info
    mp4_state->hdr.not_coded = 0;
    mp4_state->hdr.mcbpc = get_mcbpc_i_vop(ld); // mcbpc
    mp4_state->hdr.derived_mb_type = mp4_state->hdr.mcbpc & 7;

    mp4_state->hdr.cbpc = (mp4_state->hdr.mcbpc >> 4) & 3;

    mp4_state->modemap[(mp4_state->hdr.mb_ypos + 1) * mp4_state->modemap_stride + mp4_state->hdr.mb_xpos + 1] =
        mp4_state->hdr.derived_mb_type; // [Review] used in P-VOPs and to identify the video packet boundaries
    intraFlag = 1;
    // interFlag = 0;

    mp4_state->codedmap[mp4_state->hdr.mb_ypos * mp4_state->codedmap_stride + mp4_state->hdr.mb_xpos] = 0;
    mp4_state->fieldpredictedmap[(mp4_state->hdr.mb_ypos + 1) * mp4_state->fieldpredictedmap_stride + mp4_state->hdr.mb_xpos + 1] = 0;

    // Clear MVs buffer when I VOP
    if (!mp4_state->hdr.interlaced) {
        memset(&mp4_state->mv[(mp4_state->hdr.mb_ypos + 1) * mp4_state->MV_stride + mp4_state->hdr.mb_xpos + 1][0], 0,
               4 * sizeof(motion_vector_t));
    } else {
        memset(&mp4_state->mv[(mp4_state->hdr.mb_ypos + 1) * mp4_state->MV_stride + mp4_state->hdr.mb_xpos + 1][0], 0,
               4 * sizeof(motion_vector_t));
        memset(&mp4_state->mv_field[(mp4_state->hdr.mb_ypos + 1) * mp4_state->MV_stride + mp4_state->hdr.mb_xpos + 1][0], 0,
               4 * sizeof(motion_vector_t));
    }

    // If derived_mb_type is STUFFING in I-VOP, don't get one bit
    if ((!mp4_state->hdr.short_video_header) && (mp4_state->hdr.derived_mb_type == INTRA || mp4_state->hdr.derived_mb_type == INTRA_Q))
        mp4_state->hdr.ac_pred_flag = mp4_get_bits(ld, 1);

    if (mp4_state->hdr.derived_mb_type == STUFFING) {
        mp4_state->hdr.cbp = mp4_state->hdr.cbpc;
        MPEG_TS_PARSE_END(&ref->ctx->tstat);
        return 0;
    }

    mp4_state->hdr.cbpy = get_cbpy(ld, intraFlag); // cbpy
    mp4_state->hdr.cbp = (mp4_state->hdr.cbpy << 2) | mp4_state->hdr.cbpc;

    mp4_state->hdr.use_intra_dc_vlc = get_use_intra_dc_vlc(mp4_state->hdr.quantizer, mp4_state->hdr.intra_dc_vlc_thr);

    if (mp4_state->hdr.derived_mb_type == INTRA_Q) {
        mp4_state->hdr.dquant = mp4_get_bits(ld, 2);
        mp4_state->hdr.quantizer += DQtab[mp4_state->hdr.dquant];
        if (mp4_state->hdr.quantizer > 31)
            mp4_state->hdr.quantizer = 31;
        else if (mp4_state->hdr.quantizer < 1)
            mp4_state->hdr.quantizer = 1;
    }

    if (mp4_state->hdr.interlaced)
        interlaced_information(ld, mp4_state);

    if (mp4_state->hdr.packetnum != 0)
        rescue_predict(mp4_state);
    MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_HDR);

    /* the descriptors must be in the table before the blocks append their words
     * (see mp4_set_mb_info_early), and their builder corrects the cbp on the
     * way: keep the coded one for the blocks */
    int coded_cbp = mp4_state->hdr.cbp;
    mp4_set_mb_info_early(mp4_state);

    // 2. decode 6 8x8 blocks, texture decoding add
    MPEG_TS_BLK_T0(&ref->ctx->tstat);
    mp4_cache_t rb;
    mp4_cache_t *prb = NULL;
    if (mp4_state->vld_inline) {
        /* one reader for the whole macroblock, DC included */
        mp4_cache_open(&rb, ld);
        prb = &rb;
    }
    for (j = 0; j < 6; j++) {
        int coded = coded_cbp & (1 << (5 - j));
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_coeff, "block(%d), coded: %d\n", j, coded);
#endif
        if (!block_intra(ld, prb, mp4_state, &ld->block[0], j, (coded != 0))) {
            if (prb)
                mp4_cache_close(prb, ld);
            MPEG_TS_BLK_END(&ref->ctx->tstat);
            if (mp4_state->hdr.mb_xpos < (mp4_state->mb_width - 1)) {
                mp4_state->hdr.mb_xpos++;
            } else {
                mp4_state->hdr.mb_ypos++;
                mp4_state->hdr.mb_xpos = 0;
            }
            MPEG_TS_PARSE_END(&ref->ctx->tstat);
            return 0;
        }
    }
    if (prb)
        mp4_cache_close(prb, ld);
    MPEG_TS_BLK_END(&ref->ctx->tstat);
    MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_BLK);

    mp4_state->quant_store[(mp4_state->hdr.mb_ypos + 1) * mp4_state->quant_store_stride + mp4_state->hdr.mb_xpos + 1] =
        mp4_state->hdr.quantizer;

    if (mp4_state->hdr.mb_xpos < (mp4_state->mb_width - 1)) {
        mp4_state->hdr.mb_xpos++;
    } else {
        mp4_state->hdr.mb_ypos++;
        mp4_state->hdr.mb_xpos = 0;
    }

    MPEG_TS_PARSE_END(&ref->ctx->tstat);
    return 1;
}

static void interlaced_information(mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    if ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q) || (mp4_state->hdr.cbp != 0))
        mp4_state->hdr.dct_type = mp4_get_bits(ld, 1);

    // review: check this IF expression
    if (((mp4_state->hdr.prediction_type == P_VOP) &&
         ((mp4_state->hdr.derived_mb_type == INTER) || (mp4_state->hdr.derived_mb_type == INTER_Q))) ||
        ((mp4_state->hdr.sprite_usage == GMC_SPRITE) && (mp4_state->hdr.prediction_type == S_VOP) && (mp4_state->hdr.derived_mb_type < 2) &&
         (!mp4_state->hdr.mcsel)) ||
        ((mp4_state->hdr.prediction_type == B_VOP) && (mp4_state->hdr.mb_type != MB_TYPE_1))) {
        mp4_state->hdr.field_prediction = mp4_get_bits(ld, 1);
    } else {
        mp4_state->hdr.field_prediction = 0;
    }

    if (mp4_state->hdr.field_prediction) {
        if ((mp4_state->hdr.prediction_type == P_VOP) || (mp4_state->hdr.prediction_type == S_VOP) ||
            ((mp4_state->hdr.prediction_type == B_VOP) && (mp4_state->hdr.mb_type != MB_TYPE_001))) {
            mp4_state->hdr.forward_top_field_reference = mp4_get_bits(ld, 1);
            mp4_state->hdr.forward_bottom_field_reference = mp4_get_bits(ld, 1);
        }
        if ((mp4_state->hdr.prediction_type == B_VOP) && (mp4_state->hdr.mb_type != MB_TYPE_0001)) {
            mp4_state->hdr.backward_top_field_reference = mp4_get_bits(ld, 1);
            mp4_state->hdr.backward_bottom_field_reference = mp4_get_bits(ld, 1);
        }
        if (mp4_state->hdr.prediction_type != B_VOP) {
            mp4_state->fieldrefmap[2 * mp4_state->hdr.mb_xpos + mp4_state->hdr.mb_ypos * mp4_state->fieldrefmap_stride] =
                mp4_state->hdr.forward_top_field_reference;
            mp4_state->fieldrefmap[2 * mp4_state->hdr.mb_xpos + mp4_state->hdr.mb_ypos * mp4_state->fieldrefmap_stride + 1] =
                mp4_state->hdr.forward_bottom_field_reference;
        }
    }
}

void interlaced_information_bvop(mp4_stream_t *ld, struct mp4_state *mp4_state)
{
    if (mp4_state->hdr.cbp != 0)
        mp4_state->hdr.dct_type = mp4_get_bits(ld, 1);

    // review: check this IF expression
    if (mp4_state->hdr.mb_type != MB_TYPE_1)
        mp4_state->hdr.field_prediction = mp4_get_bits(ld, 1);
    else
        mp4_state->hdr.field_prediction = 0;

    if (mp4_state->hdr.field_prediction) {
        if (mp4_state->hdr.mb_type != MB_TYPE_001) {
            mp4_state->hdr.forward_top_field_reference = mp4_get_bits(ld, 1);
            mp4_state->hdr.forward_bottom_field_reference = mp4_get_bits(ld, 1);
        }
        if (mp4_state->hdr.mb_type != MB_TYPE_0001) {
            mp4_state->hdr.backward_top_field_reference = mp4_get_bits(ld, 1);
            mp4_state->hdr.backward_bottom_field_reference = mp4_get_bits(ld, 1);
        }
    }
}

/*
 * P/S VOP macroblock parsing, split into header, motion vector, texture and
 * skip steps so each part stays readable.  The steps run in this order and
 * keep the original timing marks.
 */

/* Read mcbpc/cbp/dquant.  Returns 1 on success, 0 for stuffing or a bad word. */
static int p_vop_read_header(reference_t *ref, int mb_xpos, int mb_ypos,
                             int *inter_flag)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int intraFlag, interFlag;

    mp4_state->hdr.mcbpc = get_mcbpc_p_vop(ld); // mcbpc
    mp4_state->hdr.derived_mb_type = mp4_state->hdr.mcbpc & 7;
    mp4_state->hdr.cbpc = (mp4_state->hdr.mcbpc >> 4) & 3;

    mp4_state->modemap[(mb_ypos + 1) * mp4_state->modemap_stride + mb_xpos + 1] =
        mp4_state->hdr.derived_mb_type; // [Review] used in P-VOPs and to identify the video packet boundaries
    intraFlag = ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) ? 1 : 0;
    interFlag = (!intraFlag);

    if ((mp4_state->hdr.prediction_type == S_VOP) && (mp4_state->hdr.sprite_usage == GMC_SPRITE)) {
        if ((mp4_state->hdr.derived_mb_type == INTER) || (mp4_state->hdr.derived_mb_type == INTER_Q))
            mp4_state->hdr.mcsel = mp4_get_bits1(ld);
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "  S vop, mcsel: %d\n", mp4_state->hdr.mcsel);
#endif
    }

    if ((intraFlag) && (!mp4_state->hdr.short_video_header))
        mp4_state->hdr.ac_pred_flag = mp4_get_bits(ld, 1);

    if (mp4_state->hdr.derived_mb_type == STUFFING)
        return 0;

    mp4_state->hdr.cbpy = get_cbpy(ld, intraFlag); // cbpy
    mp4_state->hdr.cbp = (mp4_state->hdr.cbpy << 2) | mp4_state->hdr.cbpc;

    mp4_state->hdr.use_intra_dc_vlc = get_use_intra_dc_vlc(mp4_state->hdr.quantizer, mp4_state->hdr.intra_dc_vlc_thr);

    if ((mp4_state->hdr.derived_mb_type == INTER_Q) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "  %s\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
#endif
        mp4_state->hdr.dquant = mp4_get_bits(ld, 2);
        mp4_state->hdr.quantizer += DQtab[mp4_state->hdr.dquant];
        if (mp4_state->hdr.quantizer > 31)
            mp4_state->hdr.quantizer = 31;
        else if (mp4_state->hdr.quantizer < 1)
            mp4_state->hdr.quantizer = 1;
    }

    if (mp4_state->hdr.interlaced) {
        interlaced_information(ld, mp4_state);
        mp4_state->fieldpredictedmap[(mb_ypos + 1) * mp4_state->fieldpredictedmap_stride + (mb_xpos + 1)] =
            (mp4_state->hdr.field_prediction == 1) ? 1 : 0;
    }

    *inter_flag = interFlag;
    return 1;
}

/* Read the motion vectors of an inter or intra macroblock. */
static int p_vop_read_mv(reference_t *ref, int mb_xpos, int mb_ypos)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int j;

    if ((mp4_state->hdr.derived_mb_type == INTER || mp4_state->hdr.derived_mb_type == INTER_Q)) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "  %s\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
#endif
        if (!mp4_state->hdr.mcsel) {
            if (!mp4_state->hdr.interlaced) {
                if (!set_mv(ld, mp4_state, mb_xpos, mb_ypos, -1))
                    return 0; // mv
            } else {
                if (!set_mv_interlaced(ld, mp4_state, mb_xpos, mb_ypos, 0 /* frame mb or top field mv */))
                    return 0;

                if (mp4_state->hdr.field_prediction) {
                    // fixme: here I read the field motion vectors, I need to put them in a separate structure
                    if (!set_mv_interlaced(ld, mp4_state, mb_xpos, mb_ypos, 1 /* bottom field mv */))
                        return 0;
                }
            }
        } else {
#ifdef MPEG4_DUMP_ENABLE
            fprintf(ref->ctx->fp_mb_info, "  %d\n", mp4_state->hdr.mcsel);
#endif
            memset(&mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
            memset(&mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
        }
    } else if (mp4_state->hdr.derived_mb_type == INTER4V) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "%s\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
#endif
        for (j = 0; j < 4; j++) {
            if (!set_mv(ld, mp4_state, mb_xpos, mb_ypos, j))
                return 0; // mv
        }
    } else { // INTRA
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "  intra\n");
#endif
        if (!mp4_state->hdr.interlaced) {
            int i;
            for (i = 0; i < 4; i++) {
                mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].x = 0;
                mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].y = 0;
            }
        } else {
            int i;
            for (i = 0; i < 4; i++) {
                mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].x = 0;
                mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].y = 0;
                mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].x = 0;
                mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].y = 0;
            }
        }
    }

    return 1;
}

/* Motion compensation and the six coded blocks. */
static int p_vop_decode_texture(reference_t *ref, int inter_flag, int coded_cbp)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int j;

    // motion compensation
    if (inter_flag) {
        // 1) MC

        if (mp4_state->hdr.mcsel) {
            // set_gmc_mv is used for mv pred in next mb
            mp4_state->set_gmc_mv(mp4_state);
        } else {
            reconstruct(ref);
        }
        MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_MC);

        mp4_set_mb_info_early(mp4_state);

        // 2) IQ/IDCT and reconstruct, texture decoding add
        MPEG_TS_BLK_T0(&ref->ctx->tstat);
        mp4_cache_t rb;
        mp4_cache_t *prb = NULL;
        if (mp4_state->vld_inline) {
            mp4_cache_open(&rb, ld);
            prb = &rb;
        }
        for (j = 0; j < 6; j++) {
            int coded = coded_cbp & (1 << (5 - j));

            if (coded) {
                if (!block_inter(ref, ld, prb, mp4_state, &ld->block[0], j, (coded != 0))) {
                    if (prb)
                        mp4_cache_close(prb, ld);
                    MPEG_TS_BLK_END(&ref->ctx->tstat);
                    MPEG_TS_PARSE_END(&ref->ctx->tstat);
                    return 0;
                }
            }
        }
        if (prb)
            mp4_cache_close(prb, ld);
        MPEG_TS_BLK_END(&ref->ctx->tstat);
        MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_BLK);

    } else {
        rescue_predict(mp4_state);
        MPEG_TS_BLK_T0(&ref->ctx->tstat);
        mp4_cache_t rb;
        mp4_cache_t *prb = NULL;
        if (mp4_state->vld_inline) {
            mp4_cache_open(&rb, ld);
            prb = &rb;
        }
        for (j = 0; j < 6; j++) {
            int coded = coded_cbp & (1 << (5 - j));

            if (!block_intra(ld, prb, mp4_state, &ld->block[0], j, (coded != 0))) {
                if (prb)
                    mp4_cache_close(prb, ld);
                MPEG_TS_BLK_END(&ref->ctx->tstat);
                MPEG_TS_PARSE_END(&ref->ctx->tstat);
                return 0;
            }
        }
        if (prb)
            mp4_cache_close(prb, ld);
        MPEG_TS_BLK_END(&ref->ctx->tstat);
        MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_BLK);
    }

    return 1;
}

/* A not coded macroblock repeats the reference two pictures back. */
static void p_vop_skip_mb(reference_t *ref, int mb_xpos, int mb_ypos)
{
    struct mp4_state *mp4_state = ref->mp4_state;

#ifdef MPEG4_DUMP_ENABLE
    fprintf(ref->ctx->fp_mb_info, "  not_coded mb\n");
#endif
    mp4_state->hdr.derived_mb_type = INTER;
    if (!mp4_state->hdr.interlaced) {
        memset(&mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
    } else {
        memset(&mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
        memset(&mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
    }

    if ((mp4_state->hdr.prediction_type == S_VOP) && (mp4_state->hdr.sprite_usage == GMC_SPRITE)) {
#ifdef MPEG4_DUMP_ENABLE
        fprintf(ref->ctx->fp_mb_info, "  SVOP, GMC_SPRITE\n");
        fprintf(ref->ctx->fp_mb_info, "  gmc luma mv(%ld %ld)\n", mp4_state->gmc_lum_mv_x, mp4_state->gmc_lum_mv_y);
        fprintf(ref->ctx->fp_mb_info, "  gmc luma mv(%ld %ld)\n", mp4_state->gmc_chrom_mv_x, mp4_state->gmc_chrom_mv_y);
#endif
        mp4_state->set_gmc_mv(mp4_state);
    } else {
        // otherwise the data in this macroblock is exactly the same as 2 frames ago, no need to do reconstruction
    }
    mp4_state->modemap[(mb_ypos + 1) * mp4_state->modemap_stride + mb_xpos + 1] =
        NOT_CODED; // [Review] used in P-VOPs and to identify the video packet boundaries
    mp4_state->fieldpredictedmap[(mb_ypos + 1) * mp4_state->fieldpredictedmap_stride + (mb_xpos + 1)] = 0;
    MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_SKIP);
}

/* Book the quantiser and advance to the next macroblock. */
static void p_vop_next_mb(struct mp4_state *mp4_state)
{
    mp4_state->quant_store[(mp4_state->hdr.mb_ypos + 1) * mp4_state->quant_store_stride + mp4_state->hdr.mb_xpos + 1] =
        mp4_state->hdr.quantizer;

    if (mp4_state->hdr.mb_xpos < (mp4_state->mb_width - 1)) {
        mp4_state->hdr.mb_xpos++;
    } else {
        mp4_state->hdr.mb_ypos++;
        mp4_state->hdr.mb_xpos = 0;
    }
}

// return 1 if succesfull
// return 0 on error or if derived_mb_type is stuffing
int macroblock_p_vop(reference_t *ref)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int inter_flag = 0;
    int coded_cbp;
    int mb_xpos = mp4_state->hdr.mb_xpos;
    int mb_ypos = mp4_state->hdr.mb_ypos;

    mp4_state->hdr.mcsel = 0;

    mp4_state->mb_cfg_early = 0;	// stale flag from a stuffing/error macroblock

    MPEG_TS_PARSE_T0(&ref->ctx->tstat);

    dump_mb_xy_for_trace(mp4_state);

    mp4_state->hdr.not_coded = mp4_get_bits(ld, 1);

    mp4_state->codedmap[mb_ypos * mp4_state->codedmap_stride + mb_xpos] = mp4_state->hdr.not_coded;

    // coded macroblock or I-VOP
    if (mp4_state->hdr.not_coded) {
        p_vop_skip_mb(ref, mb_xpos, mb_ypos);
    } else {
        if (!p_vop_read_header(ref, mb_xpos, mb_ypos, &inter_flag)) {
            MPEG_TS_PARSE_END(&ref->ctx->tstat);
            return 0;
        }

        MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_HDR);

        if (!p_vop_read_mv(ref, mb_xpos, mb_ypos)) {
            MPEG_TS_PARSE_END(&ref->ctx->tstat);
            return 0;
        }

        /* the motion vector part of the phase ends here.  The descriptor build
         * below used to sit before this mark and was charged to PARSE_MV, which
         * made that bucket look like MV decoding; it is booked to
         * MPEG_TS_TAB_MBINFO now (mp4_set_mb_info_early arms that mark). */
        MPEG_TS_PARSE_ACC(&ref->ctx->tstat, MPEG_TS_PARSE_MV);

        /* the descriptors have to be in the table before the blocks append
         * their coefficient words (see mp4_set_mb_info_early), and the
         * descriptor builder corrects the cbp on the way: keep the coded one
         * for the blocks */
        coded_cbp = mp4_state->hdr.cbp;
        /* An inter entry carries the chroma MVs, which only the MC below
         * derives: it is built after that, or it holds the previous
         * macroblock's.  An intra entry has no MVs. */
        if (!inter_flag)
            mp4_set_mb_info_early(mp4_state);

        if (!p_vop_decode_texture(ref, inter_flag, coded_cbp))
            return 0;
    }

    p_vop_next_mb(mp4_state);

    MPEG_TS_PARSE_END(&ref->ctx->tstat);
    return 1;
}

int get_next_next_slice_mba(reference_t *ref, int nbits)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    mp4_stream_t *ld = ref->ld;
    int byte_offset1;
    char t1, t2, t3, t4;
    unsigned int value;
    int m_mbaSize, i, j;

    if (!mp4_state->packet_format) {
        const unsigned char *mrdptr;
        int find_resync = 0;

        mrdptr = ld->bits.rdptr - 4 - (32 - ld->bits.bitcnt) / 8;
        while (mrdptr < (ld->bits.startptr + ld->bits.length - 4)) {
            if (*mrdptr == 0x00 && *(mrdptr + 1) == 0x00 && (*(mrdptr + 2) & 0x80) == 0x80) {
                find_resync = 1;
                break;
            }
            mrdptr++;
        }

        if (!find_resync) {
            value = mp4_state->mb_height * mp4_state->mb_width;
            return value;
        }

        j = mp4_state->hdr.mba_size - 1;
        for (i = 0; i < 6 && MBA_NumMBs[i] < j; i++) {

        }
        if (i < 6) {
            m_mbaSize = MBA_FieldWidth[i];
        } else {
            loge("mba_size %d is past the resync mba table, whole picture assumed",
                 mp4_state->hdr.mba_size);
            value = mp4_state->mb_height * mp4_state->mb_width;
            return value;
        }

        value = ((*(mrdptr + 2)) << 8) | (*(mrdptr + 3));
        value &= 0x3fff;
        value >>= 14 - m_mbaSize;
    } else {
        if (mp4_state->hdr.gob_number != (mp4_state->packet_num - 1)) {
            byte_offset1 = mp4_state->data_offset[mp4_state->hdr.gob_number + 1];
            if (!byte_offset1) {
                value = mp4_state->mb_height * mp4_state->mb_width;
                return value;
            }
        } else {
            value = mp4_state->mb_height * mp4_state->mb_width;
            return value;
        }

        t1 = *(ref->ld->bits.startptr + byte_offset1 + 2);
        t2 = *(ref->ld->bits.startptr + byte_offset1 + 3);
        t3 = *(ref->ld->bits.startptr + byte_offset1 + 4);
        t4 = *(ref->ld->bits.startptr + byte_offset1 + 5);
        value = (t1 << 24) | (t2 << 16) | (t3 << 8) | t4;
        value >>= (32 - nbits);
    }
    return value;
}


int get_ssc(reference_t *ref)
{
    mp4_stream_t *ld = ref->ld;
    unsigned int w, w0;
    int n;
    unsigned int msb = (1 << 17) - 1;

    w0 = mp4_show_bits(ld, 24);
    w = w0 >> 7;

    for (n = 0; w != 1 && n < 7; n++) {
        if (w)
            break;
        w = w0 >> (6 - n);
        w &= msb;
    }

    if (w == 1) {
        mp4_flush_bits(ld, 17 + n);
        return (0);
    } else {
        return (-1);
    }
    return -1;
}

/*
 * Short video header (H.263 style) macroblock parsing, split into header,
 * motion vector, texture, skip and finish steps.  The stuffing loop stays in
 * the header reader.
 */

/* Returns 1 for a coded MB, 0 for a not coded one, -1 for an invalid mb_type. */
static int svh_read_header(reference_t *ref, int *inter_flag)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int intraFlag, interFlag;
    int mb_xpos = mp4_state->hdr.mb_xpos;
    int mb_ypos = mp4_state->hdr.mb_ypos;

    for (;;) {
        if (mp4_state->hdr.prediction_type != I_VOP)
            mp4_state->hdr.not_coded = mp4_get_bits(ld, 1);
        else
            mp4_state->hdr.not_coded = 0;

        mp4_state->codedmap[mb_ypos * mp4_state->codedmap_stride + mb_xpos] = mp4_state->hdr.not_coded;

        if (mp4_state->hdr.not_coded && mp4_state->hdr.prediction_type != I_VOP)
            return 0;

        if (mp4_state->hdr.prediction_type == I_VOP)
            mp4_state->hdr.mcbpc = get_mcbpc_i_vop(ld); // mcbpc
        else
            mp4_state->hdr.mcbpc = get_mcbpc_p_vop(ld); // mcbpc
        mp4_state->hdr.derived_mb_type = mp4_state->hdr.mcbpc & 7;

        // stuffing MB: read the next macroblock header
        if (mp4_state->hdr.derived_mb_type == 7)
            continue;

        mp4_state->hdr.cbpc = (mp4_state->hdr.mcbpc >> 4) & 3;

        mp4_state->modemap[(mb_ypos + 1) * mp4_state->modemap_stride + mb_xpos + 1] =
            mp4_state->hdr.derived_mb_type; // [Review] used in P-VOPs and to identify the video packet boundaries

        if (mp4_state->hdr.derived_mb_type == NOT_VALID) {
            loge("Invalid mb_type:%d", mp4_state->hdr.derived_mb_type);
            return -1;
        }

        intraFlag = ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) ? 1 : 0;
        interFlag = (!intraFlag);

        if ((intraFlag) && (!mp4_state->hdr.short_video_header || mp4_state->hdr.h263_aic)) {
            mp4_state->hdr.ac_pred_flag = mp4_get_bits(ld, 1);
            if (mp4_state->hdr.h263_aic && mp4_state->hdr.ac_pred_flag)
                mp4_state->hdr.h263_aic_dir = mp4_get_bits(ld, 1); // 1: AINTRA_Mode_horiz, 0:AINTRA_MODE_VERT
        } else {
            mp4_state->hdr.ac_pred_flag = 0;
        }
        if (mp4_state->hdr.derived_mb_type != STUFFING) {
            mp4_state->hdr.cbpy = get_cbpy(ld, intraFlag); // cbpy
            mp4_state->hdr.cbp = (mp4_state->hdr.cbpy << 2) | mp4_state->hdr.cbpc;
        } else {
            return 0; // stuffing bits - return
        }
        mp4_state->hdr.use_intra_dc_vlc = get_use_intra_dc_vlc(mp4_state->hdr.quantizer, mp4_state->hdr.intra_dc_vlc_thr);

        if (mp4_state->hdr.derived_mb_type == INTER_Q || mp4_state->hdr.derived_mb_type == INTRA_Q) {

            if (mp4_state->hdr.modified_qantization) {

                if (mp4_get_bits(ld, 1)) {
                    mp4_state->hdr.dquant = gNewTAB_DQUANT_MQ[mp4_state->hdr.quantizer][mp4_get_bits(ld, 1)];
                    mp4_state->hdr.quantizer += mp4_state->hdr.dquant;

                } else {
                    int m_tmp;
                    m_tmp = mp4_state->hdr.quantizer;
                    mp4_state->hdr.quantizer = mp4_get_bits(ld, 5);
                    mp4_state->hdr.dquant = mp4_state->hdr.quantizer - m_tmp;
                }
            } else {
                mp4_state->hdr.dquant = mp4_get_bits(ld, 2);
                mp4_state->hdr.quantizer += DQtab[mp4_state->hdr.dquant];
                if (mp4_state->hdr.quantizer > 31)
                    mp4_state->hdr.quantizer = 31;
                else if (mp4_state->hdr.quantizer < 1)
                    mp4_state->hdr.quantizer = 1;
            }
        }

        *inter_flag = interFlag;
        return 1;
    }
}

/* Read the motion vectors of an inter or intra macroblock. */
static int svh_read_mv(reference_t *ref)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int j;

    if (mp4_state->hdr.derived_mb_type == INTER || mp4_state->hdr.derived_mb_type == INTER_Q) {

        if (!set_mv(ld, mp4_state, mp4_state->hdr.mb_xpos, mp4_state->hdr.mb_ypos, -1))
            return 0; // mv
    } else if (mp4_state->hdr.derived_mb_type == INTER4V) {
        for (j = 0; j < 4; j++) {

            if (!set_mv(ld, mp4_state, mp4_state->hdr.mb_xpos, mp4_state->hdr.mb_ypos, j))
                return 0; // mv
        }
    } else {// intra
        if (mp4_state->hdr.prediction_type == P_VOP)
            memset(&mp4_state->mv[(mp4_state->hdr.mb_ypos + 1) * mp4_state->MV_stride + mp4_state->hdr.mb_xpos + 1][0], 0,
                   4 * sizeof(motion_vector_t));
    }

    return 1;
}

/* Motion compensation and texture decoding of a coded macroblock. */
static void svh_decode_texture(reference_t *ref, int inter_flag)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int j;

    // motion compensation
    if (inter_flag) {
        reconstruct(ref);
        // texture decoding add
        for (j = 0; j < 6; j++) {
            int coded = mp4_state->hdr.cbp & (1 << (5 - j));
            if (coded) {
                block_inter(ref, ld, NULL, mp4_state, &ld->block[0], j, (coded != 0));
            }
        }
    } else {
        if ((mp4_state->hdr.prediction_type == P_VOP) || (mp4_state->hdr.prediction_type == S_VOP) || (mp4_state->hdr.packetnum != 0))
            rescue_predict(mp4_state);

        // texture decoding add
        for (j = 0; j < 6; j++) {
            int coded = mp4_state->hdr.cbp & (1 << (5 - j));

            block_intra(ld, NULL, mp4_state, &ld->block[0], j, (coded != 0));
        }
    }
}

/* A not coded macroblock copies the co-located one from the previous picture. */
static void svh_skip_mb(reference_t *ref, int mb_xpos, int mb_ypos)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    memset(&mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0], 0, 4 * sizeof(motion_vector_t));
    // Add the valid condition
    mp4_state->modemap[(mb_ypos + 1) * mp4_state->modemap_stride + mb_xpos + 1] = 0;
    mp4_state->hdr.derived_mb_type = INTER;
}

/* Book the quantiser, update the edge counters and advance the position. */
static void svh_finish_mb(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    if (mp4_state->hdr.gob_edge.ileft)
        mp4_state->hdr.gob_edge.ileft--;
    if (mp4_state->hdr.gob_edge.iabove)
        mp4_state->hdr.gob_edge.iabove--;
    mp4_state->quant_store[(mp4_state->hdr.mb_ypos + 1) * mp4_state->quant_store_stride + mp4_state->hdr.mb_xpos + 1] =
        mp4_state->hdr.quantizer;

    if (mp4_state->hdr.mb_xpos < (mp4_state->mb_width - 1)) {
        mp4_state->hdr.mb_xpos++;
    } else {
        mp4_state->hdr.mb_ypos++;
        mp4_state->hdr.mb_xpos = 0;
    }
}

// Purpose: generic macroblock function - used for short header decoding
int macroblock(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    int inter_flag = 0;
    int mb_xpos = mp4_state->hdr.mb_xpos;
    int mb_ypos = mp4_state->hdr.mb_ypos;
    int ret;

    /* 48 bytes instead of the 3KB matrix, see config_mb_coeffs() */
    memset(mp4_state->nz_mask, 0, sizeof(mp4_state->nz_mask));

    if (mb_xpos < (mp4_state->mb_width - 1)) {
        if (!mb_xpos)
            mp4_state->hdr.gob_edge.ileft = 1;
    }

    ret = svh_read_header(ref, &inter_flag);
    if (ret < 0)
        return -1;

    if (ret > 0) {
        if (!svh_read_mv(ref))
            return 0; // mv
        svh_decode_texture(ref, inter_flag);
    } else {
        svh_skip_mb(ref, mb_xpos, mb_ypos);
    }

    svh_finish_mb(ref);

    return 1;
}

int get_gob_hdr(reference_t *ref, int gob_index)
{
    mp4_stream_t *ld = ref->ld;
    struct mp4_state *mp4_state = ref->mp4_state;
    int i, j;

    if (mp4_state->hdr.slice_structured) {
        mp4_state->hdr.gob_edge.iabove = mp4_state->mb_width;
        mp4_state->hdr.gob_edge.ileft = 1;
    }

    mp4_state->hdr.gob_header_emtpy = 1;

    if (mp4_state->hdr.gob_number != 0) {
        if (next_bits(ld, 17) == RESYNC_MARKER) {
            if (mp4_get_bits(ld, 17) != RESYNC_MARKER) {
                return 0; // resync marker not found!
            }
            mp4_state->hdr.gob_number = mp4_get_bits(ld, 5);
            mp4_get_bits(ld, 2);
            mp4_state->hdr.quant_scale = mp4_get_bits(ld, 5);
            mp4_state->hdr.quantizer = mp4_state->hdr.quant_scale;
            mp4_state->hdr.use_intra_dc_vlc =
                get_use_intra_dc_vlc(mp4_state->hdr.quantizer, mp4_state->hdr.intra_dc_vlc_thr);
            mp4_state->hdr.gob_header_emtpy = 0;
        }
    }

    // Mask the GOB boundary
    if (!mp4_state->hdr.gob_header_emtpy) {
        mark_packet_boundary(mp4_state, mp4_state->hdr.mba);
        mp4_state->hdr.gob_header_emtpy = 0;
    }

    for (i = 0; i < mp4_state->hdr.num_mb_in_gob; i++) {
        for (j = 0; j < 6; j++) {
        }

        while (!macroblock(ref)) {
            mp4_set_mb_info(mp4_state); // storing stuffing MB information
        };

        mp4_set_mb_info(mp4_state);

        mp4_state->hdr.mba++;
        mp4_state->hdr.macroblock_number = mp4_state->hdr.mba;
    }

    if ((next_bits(ld, 17) != RESYNC_MARKER) && (next_bits_byte_aligned(ld, 17, 1) == RESYNC_MARKER)) {
        byte_align(ld);
    }

    mp4_state->hdr.gob_number++;

    return 1;
}
