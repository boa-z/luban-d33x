/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 decore interface
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <limits.h>

#include "mp4_decore.h"
#include "mp4_getbits.h"
#include "mp4_header.h"
#include "mp4_recon.h"
#include "mp4_vars.h"
#include "mp4_vld.h"
#include "mp4_vld_r.h"
#include "mp4_vlc9.h"
#include "mp4_tables.h"
#include "mpeg_register.h"
#include "mpeg4_decoder.h"
#include "rotation_config.h"
#include "mpp_mem.h"


/* 1080p I pictures use 1.8-2.1 MB, 4 MiB leaves ~2x margin */
#define MPEG4_MB_CFG_BUF_SIZE	(4 * 1024 * 1024)

/*
 * Runtime switches, read once, so a board A/B needs no rebuild:
 *   MPEG4_VE_OVERLAP=0  run the engine synchronously (the pre-overlap order)
 *   MPEG4_VE_TRACE=1    print the picture phases, to locate a stall
 */

static int mp4_ve_overlap_wanted(void)
{
    static int want = -1;

    if (want < 0) {
        const char *v = getenv("MPEG4_VE_OVERLAP");

        want = (v && v[0] == '0') ? 0 : 1;
    }

    return want;
}

int mp4_ve_trace_on(void)
{
    static int on = -1;

    if (on < 0) {
        const char *v = getenv("MPEG4_VE_TRACE");

        on = (v && v[0] == '1') ? 1 : 0;
    }

    return on;
}

static void mp4_update_frame_refs_early(struct mp4_state *_mp4_state);
static void mp4_update_frame_refs_commit(reference_t *ref, struct mp4_state *mp4_state);
static void mp4_set_ivop_mbinfo(struct mp4_state *_mp4_state);
static void mp4_set_pvop_mbinfo(struct mp4_state *_mp4_state);
static void mp4_set_bvop_mbinfo(struct mp4_state *_mp4_state);
static void mp4_set_svop_mbinfo(struct mp4_state *_mp4_state);
// int mp4_compare_result(reference_t *ref);

/* The pool that owns the decoded pictures and their reference frames. */
static struct frame_manager *ref_frame_manager(reference_t *ref)
{
    struct mpeg4_ctx *s = ref->ctx;

    return s->fm_ref ? s->fm_ref : s->decoder.fm;
}

/* Slots below ref_frame_num hold reference frames, the rotated outputs after
 * them live in decoder.fm. */
static struct frame_manager *slot_manager(reference_t *ref, int slot)
{
    struct mpeg4_ctx *s = ref->ctx;

    if (s->fm_ref && slot >= s->ref_frame_num)
        return s->decoder.fm;
    return ref_frame_manager(ref);
}

void mp4_get_rotmir_offset(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    int rotate = MPP_ROTATION_GET(ref->ctx->decoder.rotmir_flag);
    int flip_v = MPP_FLIP_V_GET(ref->ctx->decoder.rotmir_flag);
    int flip_h = MPP_FLIP_H_GET(ref->ctx->decoder.rotmir_flag);

    ref->h_offset = 0;
    ref->v_offset = 0;
    ref->rotmir_h_stride = mp4_state->mb_width * 16;
    ref->rotmir_v_stride = mp4_state->mb_height * 16;
    ref->rotmir_h_real_size = mp4_state->horizontal_size;
    ref->rotmir_v_real_size = mp4_state->vertical_size;

    const rotation_config *config = find_rotation_config(rotate, flip_h, flip_v);
    if (config != NULL) {
        if (config->set_h_offset) {
            ref->h_offset = ref->rotmir_h_stride - ref->rotmir_h_real_size;
        }

        if (config->set_v_offset) {
            ref->v_offset = ref->rotmir_v_stride - ref->rotmir_v_real_size;
        }

        if (config->h_v_switch) {
            swap_val(&ref->h_offset, &ref->v_offset);
            swap_val(&ref->rotmir_h_real_size, &ref->rotmir_v_real_size);
            swap_val(&ref->rotmir_h_stride, &ref->rotmir_v_stride);
        }

        logi("Found matching : rotate=%d, flip_h=%d, flip_v=%d",
             config->rotate, config->flip_h, config->flip_v);
    }
}

static int mp4_state_alloc(reference_t *ref, struct mp4_state *mp4_state, int hor_size, int ver_size);
static void mp4_state_free(reference_t *ref, struct mp4_state *mp4_state);

static int decore_init(reference_t *ref);
static void free_phy_buffer(reference_t *ref);

/**
 * Handle decoder init
 * Initialize decoder with provided parameters
 */
int decore_init_handler(struct mpeg4_ctx* s)
{
    int err;
    reference_t *ref = &s->ref;

    /* the parser reaches its decoder through this, never through a file level
     * pointer: two instances share nothing */
    ref->ctx = s;

    err = decore_init(ref);
    if (err != DEC_OK) {
        decore_release(ref);
        return err;
    }

    return DEC_OK;
}

/**
 * Handle decoder release
 * Release all allocated decoder resources
 */
int decore_release_handler(struct mpeg4_ctx* s)
{
    reference_t *ref = &s->ref;

    /* the job still holds the hardware and frames that are about to be freed */
    ve_mpeg4_finish_pending(s);

    decore_dealloc(ref);
    decore_release(ref);
    return DEC_OK;
}

/**
 * Handle frame decoding
 * Process video frames for decoding
 */
int decore_frame_handler(struct mpeg4_ctx* s, dec_frame_t *dec_frame)
{
    reference_t *ref;
    int success;

    if (!s || !dec_frame)
        return -1;

    if (dec_frame->length == 0)
        return DEC_OK;

    /* decore_frame() takes an int length, and the bit reader needs bytes */
    if (!dec_frame->bitstream || dec_frame->length > INT_MAX)
        return -1;

    ref = &s->ref;
    if (!ref->mp4_state || !ref->ld) {
        loge("mpeg4 decoder is not initialised");
        return -1;
    }

    success = decore_frame(ref, (unsigned char *)dec_frame->bitstream, dec_frame->length);

    if (success == 0)
        return DEC_OK;

    if (success == DECORE_ACT_NO_EMPTY_FRAME) {
        return DECORE_ACT_NO_EMPTY_FRAME;
    }

    if (success > 0)
        return success;

    return DEC_BAD_FORMAT;
}

static void init_platform_vld(struct mp4_state *mp4_state)
{
    /* build the 9 bit B-16/B-17 tables once, see mp4_vlc9.c */
    mp4_vlc9_init();

    /*
     * The plain intra/inter variants are inlined and keep the reader in
     * locals (mp4_vld_inl.h); the other ones are called through the
     * function pointers.
     */
    mp4_state->vld_inline = 0;
    mp4_state->vld_intra_fun = NULL;
    mp4_state->vld_inter_fun = NULL;

    // Mask using RVLC for B-VOP
    if (!mp4_state->hdr.reversible_vlc || mp4_state->hdr.prediction_type == B_VOP) {
        if (mp4_state->hdr.short_video_header) {
            mp4_state->vld_intra_fun = vld_shv_dct;
            mp4_state->vld_inter_fun = vld_shv_dct;
        } else {
            mp4_state->vld_inline = 1;
        }
    } else {
        mp4_state->vld_intra_fun = rvld_intra_dct;
        mp4_state->vld_inter_fun = rvld_inter_dct;
    }
}

// if this function is changed to return error code in any case, it must de-allocate all allocated resources first
static int decore_init(reference_t *ref)
{
    struct mp4_state *mp4_state;

    /* dimension dependent buffers are allocated on the first frame */
    ref->decoder_allocated = 0;

    ref->mp4_state = (struct mp4_state *)mpp_alloc(sizeof(struct mp4_state));
    ref->ld = (mp4_stream_t *)mpp_alloc(sizeof(mp4_stream_t));

    if (!ref->mp4_state || !ref->ld) {
        if (ref->mp4_state)
            mpp_free(ref->mp4_state);
        if (ref->ld)
            mpp_free(ref->ld);
        ref->mp4_state = NULL;
        ref->ld = NULL;
        return DEC_MEMORY;
    }

    memset(ref->mp4_state, 0, sizeof(struct mp4_state));

    mp4_state = (struct mp4_state *)ref->mp4_state;
    mp4_state->ctx = ref->ctx;

    // default value for user data fields
    mp4_state->userdata_build_number = 0;

    mp4_state->bad_header = DEC_BAD_FORMAT;

    mp4_state->hdr.quant_precision = 5;

    mp4_state->hdr.quant_type = 0;
    mp4_state->hdr.time_increment_resolution = 15;
    mp4_state->test_timeinc = 16;
    mp4_state->hdr.complexity_estimation_disable = 1;
    mp4_state->hdr.ts_picnum = (unsigned long)-1;


    return DEC_OK;
}

static int alloc_phy_buffer(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    int i;

    ref->mb_cfg_capacity = MPEG4_MB_CFG_BUF_SIZE;
    ref->mb_cfg_parse_idx = 0;
    ref->mb_cfg_job_idx = 0;
    ref->mb_cfg_overflow = 0;
    ref->mb_cfg_max_used = 0;
    ref->mb_cfg_phy_addr = NULL;
    ref->mb_cfg_data = NULL;
    ref->cur_mb_cfg_ptr = NULL;
    for (i = 0; i < MPEG4_MB_CFG_BUFS; i++)
        ref->mb_cfg_buf[i] = NULL;

    ref->mb_cfg_info_list_len = mp4_state->mb_width * mp4_state->mb_height * sizeof(mb_config_info_t);
    ref->mb_cfg_info_list = (mb_config_info_t *)mpp_alloc(ref->mb_cfg_info_list_len);
    if (NULL == ref->mb_cfg_info_list) {
        loge("malloc mb_cfg_info_list failed");
        ref->ve_pipeline = 0;
        return -1;
    }
    memset(ref->mb_cfg_info_list, 0, ref->mb_cfg_info_list_len);

    /* ping-pong tables sized for the measured envelope, not the worst case */
    ref->ve_pipeline = mp4_ve_overlap_wanted();
#if defined(MPEG4_DUMP_ENABLE) || defined(MPEG4_COMP_RES)
    /* a dump build reads the frame of the job just reaped */
    ref->ve_pipeline = 0;
#endif

    for (i = 0; i < MPEG4_MB_CFG_BUFS; i++) {
        if (i == 1 && !ref->ve_pipeline)
            break;

        ref->mb_cfg_buf[i] = ve_buffer_alloc(ref->ctx->ve_buf_handle,
                                             ref->mb_cfg_capacity, ALLOC_NEED_VIR_ADDR);
        if (NULL == ref->mb_cfg_buf[i]) {
            ref->ve_pipeline = 0;
            if (i == 0) {
                loge("alloc_phy_buffer failed");
                /* The caller only frees mp4_state on this path and leaves
                 * decoder_allocated at 0, so decore_dealloc() cannot release
                 * mb_cfg_info_list later. */
                free_phy_buffer(ref);
                return -1;
            }
            loge("mpeg4: second mb table buffer of %d bytes not available, VE overlap off",
                 ref->mb_cfg_capacity);
            break;
        }
        memset(ref->mb_cfg_buf[i]->vir_addr, 0, ref->mb_cfg_capacity);
    }

    if (ref->ve_pipeline)
        logi("mpeg4: VE overlap on, two %d byte mb table buffers", ref->mb_cfg_capacity);
    else
        logi("mpeg4: VE overlap off, one %d byte mb table buffer", ref->mb_cfg_capacity);

    mb_cfg_begin_picture(ref);
    return 0;
}

/* Pick the table the in-flight job does not read. */
void mb_cfg_begin_picture(reference_t *ref)
{
    int idx = ref->ve_job.active ? (ref->mb_cfg_job_idx ^ 1) : ref->mb_cfg_parse_idx;

    if (!ref->mb_cfg_buf[idx])
        idx = 0;

    ref->mb_cfg_parse_idx = idx;
    ref->mb_cfg_phy_addr = ref->mb_cfg_buf[idx];
    ref->mb_cfg_data = ref->mb_cfg_phy_addr ?
                       (uint32_t *)ref->mb_cfg_phy_addr->vir_addr : NULL;
    ref->cur_mb_cfg_ptr = ref->mb_cfg_data;
    ref->mb_cfg_overflow = 0;
}

/* Reserve the slot of one macroblock.  Checking MPEG4_MB_INFO_WORDS before the
 * first write keeps every append inside the buffer.  On overflow the writers
 * go to a scratch slot and the submit drops the picture. */
static void mb_cfg_reserve_slot(struct mp4_state *mp4_state)
{
    reference_t *ref = &mp4_state->ctx->ref;
    int mba = mp4_state->hdr.mba;

    if (!ref->mb_cfg_overflow) {
        size_t used = (size_t)(ref->cur_mb_cfg_ptr - ref->mb_cfg_data) * sizeof(uint32_t);

        if (used + MPEG4_MB_INFO_WORDS * sizeof(uint32_t) > (size_t)ref->mb_cfg_capacity) {
            ref->mb_cfg_overflow = 1;
            loge("mpeg4: mb table overflow at mb %d: used %zu of %d bytes",
                 mba, used, ref->mb_cfg_capacity);
        }
    }

    if (ref->mb_cfg_overflow) {
        ref->cur_mb_cfg_ptr = ref->mb_cfg_scratch;
        ref->mb_cfg_info_list[mba].ptr = ref->mb_cfg_scratch;
    } else {
        ref->mb_cfg_info_list[mba].ptr = ref->cur_mb_cfg_ptr;
    }
    ref->mb_cfg_info_list[mba].len = 1;
}

static void free_phy_buffer(reference_t *ref)
{
    struct mpeg4_ctx *s = ref->ctx;
    int i;

    if (s->ref.mb_cfg_max_used)
        logi("mpeg4: mb table peak %u bytes of %d", s->ref.mb_cfg_max_used,
             s->ref.mb_cfg_capacity);
    s->ref.mb_cfg_max_used = 0;

    for (i = 0; i < MPEG4_MB_CFG_BUFS; i++) {
        if (s->ref.mb_cfg_buf[i]) {
            ve_buffer_free(s->ve_buf_handle, s->ref.mb_cfg_buf[i]);
            s->ref.mb_cfg_buf[i] = NULL;
        }
    }
    s->ref.mb_cfg_phy_addr = NULL;
    s->ref.mb_cfg_data = NULL;
    s->ref.cur_mb_cfg_ptr = NULL;

    if (s->ref.mb_cfg_info_list) {
        mpp_free(s->ref.mb_cfg_info_list);
        s->ref.mb_cfg_info_list = NULL;
    }

    if (s->decoder.fm) {
        fm_destory(s->decoder.fm);
        s->decoder.fm = NULL;
    }

    if (s->fm_ref) {
        fm_destory(s->fm_ref);
        s->fm_ref = NULL;
    }
    s->ref_frame_num = 0;
}

/**
 * Initialize basic frame dimensions and properties
 * @param ref Reference structure containing decoder state
 */
static void init_frame_dimensions(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    mp4_state->hdr.mb_xsize = (mp4_state->hdr.width + 15) / 16;
    mp4_state->hdr.mb_ysize = (mp4_state->hdr.height + 15) / 16;
    mp4_state->hdr.mba_size = mp4_state->hdr.mb_xsize * mp4_state->hdr.mb_ysize;
    mp4_state->hdr.mb_in_vop_length = log2_ceil(mp4_state->hdr.mba_size);

    // set picture dimension global vars
    mp4_state->horizontal_size = mp4_state->hdr.width;
    mp4_state->vertical_size = mp4_state->hdr.height;

    mp4_state->mb_width = (mp4_state->horizontal_size + 15) / 16;
    mp4_state->mb_height = (mp4_state->vertical_size + 15) / 16;

    if (ref->ctx->decoder.rotmir_flag) {
        mp4_get_rotmir_offset(ref);
    }
}

/**
 * Initialize AC/DC prediction borders
 * @param ref Reference structure containing decoder state
 */
static void init_prediction_borders(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    ac_dc *coeff_pred = &mp4_state->coeff_pred;
    int i, j;

    /* dc prediction border */
    for (i = 0; i < (2 * mp4_state->mb_width + 1); i++) {
        coeff_pred->dc_store_lum[i] = 1024;
    }

    for (i = 1; i < (2 * mp4_state->mb_height + 1); i++) {
        coeff_pred->dc_store_lum[i * coeff_pred->dc_store_lum_stride] = 1024;
    }

    for (i = 0; i < (mp4_state->mb_width + 1); i++) {
        coeff_pred->dc_store_chr[0][i] = 1024;
        coeff_pred->dc_store_chr[1][i] = 1024;
    }

    for (i = 1; i < (mp4_state->mb_height + 1); i++) {
        coeff_pred->dc_store_chr[0][i * coeff_pred->dc_store_chr_stride] = 1024;
        coeff_pred->dc_store_chr[1][i * coeff_pred->dc_store_chr_stride] = 1024;
    }

    /* ac prediction border */
    for (i = 0; i < (2 * mp4_state->mb_width + 1); i++) {
        for (j = 0; j < 7; j++) {
            coeff_pred->ac_left_lum[i * 7 + j] = 0;
            coeff_pred->ac_top_lum[i * 7 + j] = 0;
        }
    }

    for (i = 1; i < (2 * mp4_state->mb_height + 1); i++) {
        for (j = 0; j < 7; j++) {
            coeff_pred->ac_left_lum[i * coeff_pred->ac_left_lum_stride + j] = 0;
            coeff_pred->ac_top_lum[i * coeff_pred->ac_top_lum_stride + j] = 0;
        }
    }

    for (i = 0; i < (mp4_state->mb_width + 1); i++) {
        for (j = 0; j < 7; j++) {
            coeff_pred->ac_left_chr[0][i * 7 + j] = 0;
            coeff_pred->ac_top_chr[0][i * 7 + j] = 0;
            coeff_pred->ac_left_chr[1][i * 7 + j] = 0;
            coeff_pred->ac_top_chr[1][i * 7 + j] = 0;
        }
    }

    for (i = 1; i < (mp4_state->mb_height + 1); i++) {
        for (j = 0; j < 7; j++) {
            coeff_pred->ac_left_chr[0][i * coeff_pred->ac_left_chr_stride + j] = 0;
            coeff_pred->ac_top_chr[0][i * coeff_pred->ac_top_chr_stride + j] = 0;
            coeff_pred->ac_left_chr[1][i * coeff_pred->ac_left_chr_stride + j] = 0;
            coeff_pred->ac_top_chr[1][i * coeff_pred->ac_top_chr_stride + j] = 0;
        }
    }
}

/**
 * Initialize mode borders
 * @param ref Reference structure containing decoder state
 */
static void init_mode_borders(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    int i;

    /* mode border */
    for (i = 0; i < mp4_state->mb_width + 1; i++) {
        mp4_state->modemap[i] = NOT_VALID; // INTRA; // [Review]
    }
    for (i = 0; i < mp4_state->mb_height + 1; i++) {
        mp4_state->modemap[i * mp4_state->modemap_stride] = NOT_VALID;                           // INTRA;
        mp4_state->modemap[i * mp4_state->modemap_stride + mp4_state->mb_width + 1] = NOT_VALID; // INTRA;
    }
}

/**
 * Initialize frame buffer IDs and other state variables
 * @param ref Reference structure containing decoder state
 */
static void init_frame_ids_and_state(reference_t *ref)
{
    ref->fwd_frame_id = -1;
    ref->bwd_frame_id = -1;
    ref->cur_frame_id = -1;
    ref->cur_rotmir_id = -1;
    for (int i = 0; i < MPEG4_FRAME_NUM; i++) {
        ref->frame_pending[i] = 0;
        ref->frame_render[i] = 0;
        ref->frame_pair[i] = -1;
    }
    ref->need_get_frame = 1;
    ref->pending_submit = 0;
    ref->pending_deferred = 0;
    ref->find_top_field = 0;
    ref->find_bot_field = 0;
    memset(&ref->ve_job, 0, sizeof(ref->ve_job));
}

int decore_alloc(reference_t *ref)
{
    struct mp4_state *mp4_state = ref->mp4_state;

    // Initialize frame dimensions and properties
    init_frame_dimensions(ref);

    /* Allocate MP4 state.  On failure it has already released whatever it took,
     * so bailing out here must not run the initialisers below: they write
     * through mp4_state->coeff_pred and would hit a NULL. */
    if (mp4_state_alloc(ref, mp4_state, mp4_state->horizontal_size, mp4_state->vertical_size) != 0)
        goto fail;

    // Initialize AC/DC prediction borders
    init_prediction_borders(ref);

    // Initialize mode borders
    init_mode_borders(ref);

    // Initialize frame IDs and state
    init_frame_ids_and_state(ref);

    // Allocate physical buffer
    if (alloc_phy_buffer(ref) != 0) {
        /* release what this attempt took, the next frame retries the alloc */
        mp4_state_free(ref, mp4_state);
        return DEC_MEMORY;
    }

    ref->decoder_allocated = 1;
    return 0;

fail:
    return DEC_MEMORY;
}

typedef motion_vector_t (*mv_type)[6];

/* Returns 0, or -1 after releasing whatever it had taken.  Every buffer is
 * optional from here on: mpp_free() ignores NULL, and mp4_state_free() NULLs
 * the pointers it releases, so a second pass over a partial set is a no-op
 * rather than a double free. */
static int mp4_state_alloc(reference_t *ref, struct mp4_state *mp4_state, int hor_size, int ver_size)
{
    int mb_hor_size = hor_size / 16 + 1;
    int mb_ver_size = ver_size / 16 + 1;
    int i, size;
    // motion_vector_t *vect;

    mp4_state->codedmap_stride = mb_hor_size + 1;
    mp4_state->modemap_stride = mb_hor_size + 2;
    mp4_state->quant_store_stride = mb_hor_size + 1;
    mp4_state->MV_stride = mb_hor_size + 2;
    mp4_state->fieldpredictedmap_stride = mb_hor_size + 1;
    mp4_state->fieldrefmap_stride = 2 * mb_hor_size;

    /* signed char, see the comment on these fields in mp4_vars.h; memset with -1
     * still means -1 per element because the pattern repeats per byte */
    size = (mb_ver_size + 1) * (mb_hor_size + 1) * sizeof(signed char);
    mp4_state->codedmap = (signed char *)mpp_alloc(size);
    if (!mp4_state->codedmap)
        goto fail;
    memset(mp4_state->codedmap, -1, size);

    size = (mb_ver_size + 1) * (mb_hor_size + 2) * sizeof(signed char);
    mp4_state->modemap = (signed char *)mpp_alloc(size);
    if (!mp4_state->modemap)
        goto fail;
    memset(mp4_state->modemap, -1, size);

    size = (mb_ver_size + 1) * (mb_hor_size + 1) * sizeof(char);
    mp4_state->quant_store = (char *)mpp_alloc(size);
    if (!mp4_state->quant_store)
        goto fail;
    memset(mp4_state->quant_store, 0, size);

    size = (mb_ver_size + 1) * (mb_hor_size + 1) * sizeof(signed char);
    mp4_state->fieldpredictedmap = (signed char *)mpp_alloc(size);
    if (!mp4_state->fieldpredictedmap)
        goto fail;
    memset(mp4_state->fieldpredictedmap, 0, size);

    size = 2 * mb_ver_size * mb_hor_size * sizeof(char);
    mp4_state->fieldrefmap = (char *)mpp_alloc(size);
    if (!mp4_state->fieldrefmap)
        goto fail;
    memset(mp4_state->fieldrefmap, 0, size);

    size = 6 * (mb_ver_size + 1) * (mb_hor_size + 2) * sizeof(motion_vector_t);
    mp4_state->mv = (mv_type)mpp_alloc(size);
    mp4_state->mv_field = (mv_type)mpp_alloc(size);
    mp4_state->mv_back = (mv_type)mpp_alloc(size);
    if (!mp4_state->mv || !mp4_state->mv_field || !mp4_state->mv_back)
        goto fail;
    memset(mp4_state->mv, 0, size);
    memset(mp4_state->mv_field, 0, size);
    memset(mp4_state->mv_back, 0, size);

    // ac_dc - short, see the comment on these fields in mp4_vars.h
    mp4_state->coeff_pred.dc_store_lum = (short *)mpp_alloc((2 * mb_ver_size + 1) * (2 * mb_hor_size + 1) * sizeof(short));
    mp4_state->coeff_pred.ac_left_lum = (short *)mpp_alloc((2 * mb_ver_size + 1) * (2 * mb_hor_size + 1) * 7 * sizeof(short));
    mp4_state->coeff_pred.ac_top_lum = (short *)mpp_alloc((2 * mb_ver_size + 1) * (2 * mb_hor_size + 1) * 7 * sizeof(short));
    mp4_state->coeff_pred.pAic_luma_top = (int *)mpp_alloc((2 * mb_hor_size + 1) * 8 * sizeof(int));
    mp4_state->coeff_pred.pAic_chroma0_top = (int *)mpp_alloc((mb_hor_size + 1) * 8 * sizeof(int));
    mp4_state->coeff_pred.pAic_chroma1_top = (int *)mpp_alloc((mb_hor_size + 1) * 8 * sizeof(int));
    if (!mp4_state->coeff_pred.dc_store_lum || !mp4_state->coeff_pred.ac_left_lum ||
        !mp4_state->coeff_pred.ac_top_lum || !mp4_state->coeff_pred.pAic_luma_top ||
        !mp4_state->coeff_pred.pAic_chroma0_top || !mp4_state->coeff_pred.pAic_chroma1_top)
        goto fail;

    for (i = 0; i < 2; i++) {
        mp4_state->coeff_pred.dc_store_chr[i] = (short *)mpp_alloc((mb_ver_size + 1) * (mb_hor_size + 1) * sizeof(short));
        mp4_state->coeff_pred.ac_left_chr[i] = (short *)mpp_alloc((mb_ver_size + 1) * (mb_hor_size + 1) * 7 * sizeof(short));
        mp4_state->coeff_pred.ac_top_chr[i] = (short *)mpp_alloc((mb_ver_size + 1) * (mb_hor_size + 1) * 7 * sizeof(short));
        if (!mp4_state->coeff_pred.dc_store_chr[i] || !mp4_state->coeff_pred.ac_left_chr[i] ||
            !mp4_state->coeff_pred.ac_top_chr[i])
            goto fail;
    }

    mp4_state->coeff_pred.dc_store_lum_stride = 2 * mb_hor_size + 1;
    mp4_state->coeff_pred.ac_left_lum_stride = (2 * mb_hor_size + 1) * 7;
    mp4_state->coeff_pred.ac_top_lum_stride = (2 * mb_hor_size + 1) * 7;
    mp4_state->coeff_pred.dc_store_chr_stride = mb_hor_size + 1;
    mp4_state->coeff_pred.ac_left_chr_stride = (mb_hor_size + 1) * 7;
    mp4_state->coeff_pred.ac_top_chr_stride = (mb_hor_size + 1) * 7;

    /* data partitioning tables: one entry per picture macroblock, like
     * FFmpeg's cbp_table / mb_type arrays, instead of a fixed packet cap.
     * a_mcbpc is 16 bit: get_mcbpc_p_vop() can return 255, which does not fit
     * a signed byte. */
    int mb_num = ((hor_size + 15) / 16) * ((ver_size + 15) / 16);
    size_t byte_tables = (size_t)mb_num * 8;
    size_t mcbpc_bytes = (size_t)mb_num * sizeof(int16_t);
    if ((byte_tables + mcbpc_bytes) & 1)
        byte_tables++; /* keep a_dc_store short aligned */
    size_t dpart_bytes = byte_tables + mcbpc_bytes + (size_t)mb_num * 6 * sizeof(short);
    uint8_t *p;

    mp4_state->hdr.dpart_buf = mpp_alloc(dpart_bytes);
    if (!mp4_state->hdr.dpart_buf)
        goto fail;
    memset(mp4_state->hdr.dpart_buf, 0, dpart_bytes);
    p = (uint8_t *)mp4_state->hdr.dpart_buf;

    mp4_state->hdr.a_not_coded = p; p += mb_num;
    mp4_state->hdr.a_derived_mb_type = (int8_t *)p; p += mb_num;
    mp4_state->hdr.a_cbpc = p; p += mb_num;
    mp4_state->hdr.a_ac_pred_flag = p; p += mb_num;
    mp4_state->hdr.a_cbpy = (int8_t *)p; p += mb_num;
    mp4_state->hdr.a_dquant = p; p += mb_num;
    mp4_state->hdr.a_cbp = (int8_t *)p; p += mb_num;
    mp4_state->hdr.a_mcsel = p; p += mb_num;
    if ((size_t)(p - (uint8_t *)mp4_state->hdr.dpart_buf) & 1)
        p++;
    mp4_state->hdr.a_mcbpc = (int16_t *)p; p += mcbpc_bytes;
    if ((size_t)(p - (uint8_t *)mp4_state->hdr.dpart_buf) & 1)
        p++;
    mp4_state->hdr.a_dc_store = (short (*)[6])p;

    return 0;

fail:
    loge("mp4_state_alloc: out of memory");
    mp4_state_free(ref, mp4_state);
    return -1;
}

/* release and clear.  mp4_state_alloc() frees a half built set, and the decoder
 * release path then runs this again over the same fields: without the clear the
 * second pass would be a double free.  The non NULL test keeps a caller
 * supplied free() from ever seeing NULL. */
#define MP4_FREE_NULL(_ref, _p) \
    do { \
        if (_p) { \
            mpp_free(_p); \
            (_p) = NULL; \
        } \
    } while (0)

static void mp4_state_free(reference_t *ref, struct mp4_state *mp4_state)
{
    int i;

    MP4_FREE_NULL(ref, mp4_state->modemap);
    MP4_FREE_NULL(ref, mp4_state->codedmap);
    MP4_FREE_NULL(ref, mp4_state->quant_store);
    MP4_FREE_NULL(ref, mp4_state->fieldpredictedmap);
    MP4_FREE_NULL(ref, mp4_state->fieldrefmap);

    MP4_FREE_NULL(ref, mp4_state->mv);
    MP4_FREE_NULL(ref, mp4_state->mv_field);
    MP4_FREE_NULL(ref, mp4_state->mv_back);

    MP4_FREE_NULL(ref, mp4_state->coeff_pred.dc_store_lum);
    MP4_FREE_NULL(ref, mp4_state->coeff_pred.ac_left_lum);
    MP4_FREE_NULL(ref, mp4_state->coeff_pred.ac_top_lum);
    MP4_FREE_NULL(ref, mp4_state->coeff_pred.pAic_luma_top);
    MP4_FREE_NULL(ref, mp4_state->coeff_pred.pAic_chroma0_top);
    MP4_FREE_NULL(ref, mp4_state->coeff_pred.pAic_chroma1_top);

    for (i = 0; i < 2; i++) {
        MP4_FREE_NULL(ref, mp4_state->coeff_pred.dc_store_chr[i]);
        MP4_FREE_NULL(ref, mp4_state->coeff_pred.ac_left_chr[i]);
        MP4_FREE_NULL(ref, mp4_state->coeff_pred.ac_top_chr[i]);
    }

    MP4_FREE_NULL(ref, mp4_state->hdr.dpart_buf);
    mp4_state->hdr.a_not_coded = NULL;
    mp4_state->hdr.a_mcbpc = NULL;
    mp4_state->hdr.a_derived_mb_type = NULL;
    mp4_state->hdr.a_cbpc = NULL;
    mp4_state->hdr.a_ac_pred_flag = NULL;
    mp4_state->hdr.a_cbpy = NULL;
    mp4_state->hdr.a_dquant = NULL;
    mp4_state->hdr.a_cbp = NULL;
    mp4_state->hdr.a_mcsel = NULL;
    mp4_state->hdr.a_dc_store = NULL;
}

int get_current_field_type(reference_t *ref, struct mp4_state *mp4_state) {
    if (mp4_state->hdr.interlaced && mp4_state->hdr.field_prediction) {
        if (mp4_state->hdr.top_field_first) {
            return (mp4_state->hdr.temporal_reference % 2 == 0) ? TOP_FIELD : BOTTOM_FIELD;
        } else {
            return (mp4_state->hdr.temporal_reference % 2 == 0) ? BOTTOM_FIELD : TOP_FIELD;
        }
    }
    return FRAME;
}

int check_frame_render_condition(reference_t *ref, struct mp4_state *mp4_state) {
    int field_type = get_current_field_type(ref, mp4_state);
    int need_render_frame = 0;
    if (field_type == TOP_FIELD) {
        if (ref->find_bot_field) {
            need_render_frame = 1;
            ref->find_bot_field = 0;
        } else {
            ref->find_top_field = 1;
        }
    } else if (field_type == BOTTOM_FIELD) {
        if (ref->find_top_field) {
            need_render_frame = 1;
            ref->find_top_field = 0;
        } else {
            ref->find_bot_field = 1;
        }
    } else if (field_type == FRAME) {
        need_render_frame = 1;
        ref->find_top_field = 0;
        ref->find_bot_field = 0;
    }
    return need_render_frame;
}

/**
 * Create the frame manager that holds the hardware decoded frames.  The old
 * postprocessing pipeline this comment used to describe (macroblock display,
 * deblocking and deringing into ref->display_frame) belonged to the software
 * decoder and is gone together with those buffers.
 */
static int ensure_frame_manager_created(struct mp4_state *mp4_state)
{
    struct mpeg4_ctx *s = mp4_state->ctx;
    struct frame_manager_init_cfg cfg;
    int extra;

    if (s->decoder.fm != NULL)
        return 0;

    extra = s->extra_frame_num;
    if (extra > MPEG4_EXTRA_FRAME_MAX) {
        logw("extra_frame_num %d clamped to %d", extra, MPEG4_EXTRA_FRAME_MAX);
        extra = MPEG4_EXTRA_FRAME_MAX;
    }

    cfg.width = mp4_state->mb_width * 16;
    cfg.height = mp4_state->mb_height * 16;
    cfg.stride = mp4_state->mb_width * 16;
    cfg.height_align = mp4_state->mb_height * 16;
    cfg.pixel_format = MPP_FMT_YUV420P;
    cfg.allocator = s->decoder.allocator;

    if (s->decoder.rotmir_flag) {
        /* references in their own pool, so their ids stay below 5 */
        cfg.frame_count = MPEG4_REF_NUM;
        s->fm_ref = fm_create(&cfg);
        if (NULL == s->fm_ref) {
            loge("reference frame manager create failed");
            return -1;
        }
        s->ref_frame_num = MPEG4_REF_NUM;
        /* display pool: rotated outputs and the extra display frames */
        cfg.frame_count = MPEG4_ROT_FRAME_NUM + extra;
    } else {
        /* references and display frames share one pool */
        cfg.frame_count = MPEG4_REF_NUM + extra;
        s->ref_frame_num = cfg.frame_count;
    }

    s->decoder.fm = fm_create(&cfg);
    if (NULL == s->decoder.fm) {
        loge("fm_create failed");
        if (s->fm_ref) {
            fm_destory(s->fm_ref);
            s->fm_ref = NULL;
        }
        s->ref_frame_num = 0;
        return -1;
    }

    return 0;
}

static int acquire_decode_frames(reference_t *ref)
{
    struct mpeg4_ctx *s = ref->ctx;
    struct frame_manager *rfm = NULL;
    struct frame *f = NULL;

    if (!ref->need_get_frame)
        return 0;

    rfm = ref_frame_manager(ref);
    f = fm_decoder_get_frame(rfm);
    if (f == NULL) {
        logd("no empty frame, will retry");
        MP4_VE_TRACE("frame pool empty (fwd %d bwd %d cur %d, job active %d)\n",
                     ref->fwd_frame_id, ref->bwd_frame_id, ref->cur_frame_id,
                     ref->ve_job.active);
        return DECORE_ACT_NO_EMPTY_FRAME;
    }

    /* reference frames take the first slots: their ids go to the engine */
    if (f->mpp_frame.id < 0 || f->mpp_frame.id >= s->ref_frame_num) {
        loge("Invalid frame id: %d (ref slots %d)", f->mpp_frame.id,
             s->ref_frame_num);
        fm_decoder_put_frame(ref->ctx->decoder.fm, f);
        return -1;
    }
    ref->cur_frame_id = f->mpp_frame.id;
    ref->frame[ref->cur_frame_id] = f;

    /*Update rotmir params for dynamic rotation*/
    mp4_get_rotmir_offset(ref);

    f->mpp_frame.pts = ref->ctx->curr_packet->pts;

    f->mpp_frame.buf.size.width = ref->mp4_state->mb_width * 16;
    f->mpp_frame.buf.size.height = ref->mp4_state->mb_height * 16;
    f->mpp_frame.buf.stride[0] = ref->mp4_state->mb_width * 16;
    if (f->mpp_frame.buf.format == MPP_FMT_YUV420P) {
        f->mpp_frame.buf.stride[1] = f->mpp_frame.buf.stride[0] / 2;
        f->mpp_frame.buf.stride[2] = f->mpp_frame.buf.stride[0] / 2;
    } else {
        f->mpp_frame.buf.stride[1] = f->mpp_frame.buf.stride[0];
        f->mpp_frame.buf.stride[2] = 0;
    }

    f->mpp_frame.buf.crop_en = 1;
    f->mpp_frame.buf.crop.x = 0;
    f->mpp_frame.buf.crop.y = 0;
    f->mpp_frame.buf.crop.width = ref->mp4_state->horizontal_size;
    f->mpp_frame.buf.crop.height = ref->mp4_state->vertical_size;

    if (s->decoder.rotmir_flag) {
        struct frame *rotmir_f = fm_decoder_get_frame(s->decoder.fm);
        int slot;

        if (rotmir_f == NULL) {
            logd("no empty frame for rotmir, will retry");
            fm_decoder_frame_to_render(rfm, f, 0);
            fm_decoder_put_frame(rfm, f);
            return DECORE_ACT_NO_EMPTY_FRAME;
        }
        if (rotmir_f->mpp_frame.id < 0 ||
            s->ref_frame_num + rotmir_f->mpp_frame.id >= MPEG4_FRAME_NUM) {
            loge("Invalid rotmir frame id: %d", rotmir_f->mpp_frame.id);
            /* both frames were taken from the pool and the picture is dropped */
            ref->frame[ref->cur_frame_id] = NULL;
            ref->cur_frame_id = -1;
            fm_decoder_frame_to_render(rfm, rotmir_f, 0);
            fm_decoder_put_frame(rfm, rotmir_f);
            fm_decoder_frame_to_render(rfm, f, 0);
            fm_decoder_put_frame(rfm, f);
            return -1;
        }
        slot = s->ref_frame_num + rotmir_f->mpp_frame.id;
        ref->cur_rotmir_id = slot;
        ref->frame[slot] = rotmir_f;
        rotmir_f->mpp_frame.pts = ref->ctx->curr_packet->pts;
        rotmir_f->mpp_frame.buf.size.width = ref->rotmir_h_stride;
        rotmir_f->mpp_frame.buf.size.height = ref->rotmir_v_stride;
        rotmir_f->mpp_frame.buf.stride[0] = ref->rotmir_h_stride;
        if (rotmir_f->mpp_frame.buf.format == MPP_FMT_YUV420P) {
            rotmir_f->mpp_frame.buf.stride[1] = ref->rotmir_h_stride / 2;
            rotmir_f->mpp_frame.buf.stride[2] = ref->rotmir_h_stride / 2;
        } else {
            rotmir_f->mpp_frame.buf.stride[1] = ref->rotmir_h_stride;
            rotmir_f->mpp_frame.buf.stride[2] = 0;
        }
        rotmir_f->mpp_frame.buf.crop_en = 1;
        rotmir_f->mpp_frame.buf.crop.x = ref->h_offset;
        rotmir_f->mpp_frame.buf.crop.y = ref->v_offset;
        rotmir_f->mpp_frame.buf.crop.width = ref->rotmir_h_real_size;
        rotmir_f->mpp_frame.buf.crop.height = ref->rotmir_v_real_size;
    }

    return 0;
}

/**
 * Initialize the bit reader and search for the first start code.
 * Covers the restart_decode entry: mp4_init_bits, null-frame, start-code scan.
 *
 * Returns: DECORE_ACT_OK on success,
 *          DECORE_ACT_RETURN_ZERO for handled null frames,
 *          DEC_BAD_FORMAT when no start code is found in the packet.
 */
static int decore_frame_init_bits(struct mp4_state *mp4_state, mp4_stream_t *ld,
                                  unsigned char *stream, int length)
{
    unsigned int code32;

    if (mp4_state->userdata_codec_version == 12)
        loge("not support");

    // [prefix] stuffing chunk, indicated that the encoder is buffering
    if ((length > 0) && (length <= 2) && (stream[0] == 0x7f)) {
        loge("Null Frame, Rendering Last Decoded Frame\n");
        return DECORE_ACT_RETURN_ZERO;
    }

    if (length < 8) {
        loge("packet too short: %d", length);
        return -1;
    }

    mp4_init_bits(ld, stream, length);

    mp4_state->prefixed = 0; // will avoid the delay caused by B frames

    /* Scan for a start code, bounded by the packet.  mp4_flush_bits() stops
     * advancing once it is past the end of the buffer, so an unbounded loop
     * spun forever on a damaged packet without any start code. */
    while (8 * ld->bits.length - mp4_bit_pos(ld) >= 32) {
        code32 = mp4_show_bits(ld, 32);
        if ((VO_START_CODE_MIN <= code32 && code32 <= VO_START_CODE_MAX) ||
            (VOS_START_CODE <= code32 && code32 <= VOP_START_CODE) ||
            mp4_show_bits(ld, 28) == VOL_START_CODE) {
            return DECORE_ACT_OK;
        }
        mp4_flush_bits(ld, 8);
    }

    loge("no start code in %d bytes\n", length);
    return DEC_BAD_FORMAT;
}

/**
 * Parse VOS/VOL headers for non-FLV / non-RM streams.
 * Handles get_vos_hdr, get_vso_hdr, get_usr_hdr, get_vol_hdr and their error paths.
 *
 * Returns: 0 on success, non-zero for an error code that the caller must return.
 */
static int decore_frame_parse_headers(struct mp4_state *mp4_state, mp4_stream_t *ld)
{
    int err;

    get_vos_hdr(ld, mp4_state);

    // parse VisualObject()
    if (get_vso_hdr(ld, mp4_state)) {
        if (byte_align(ld) == 8) {
            // next_start_code()
            mp4_state->prefixed = 1;
        }

        while (mp4_show_bits(ld, 32) == USR_START_CODE)
            get_usr_hdr(ld, mp4_state);
    }

    // interlace, q_type, q_matrix
    err = get_vol_hdr(ld, mp4_state);
    if (err == 0) {
        mp4_state->bad_header = 0;
    }
    if (err > 0) {
        mp4_state->bad_header = err;
        return err; // fixme: save this result so we return it again next time
    }
    if ((err < 0) && (mp4_state->bad_header != 0))
        return mp4_state->bad_header;

    return 0;
}

/**
 * Allocate decoder (if first frame), parse picture header, stuffing and GOP header.
 *
 * Returns: DECORE_ACT_OK on success,
 *          DECORE_ACT_RETURN_ZERO for early return 0 (disposable frame),
 *          negative for error codes.
 */
static int decore_frame_alloc_and_init_picture(reference_t *ref, struct mp4_state *mp4_state,
                                                mp4_stream_t *ld)
{
    int err;

    /* reject before decore_alloc(): the SHV header is what carries the size */
    get_shv_hdr(ld, mp4_state);
    if (mp4_state->hdr.short_video_header) {
        loge("mpeg4: short video header (H.263) is not supported");
        return -1;
    }

    // decoder has not been allocated yet
    if (!ref->decoder_allocated) {
        if ((mp4_state->hdr.width < 0) || (mp4_state->hdr.width > 1920) ||
            (mp4_state->hdr.height < 0) || (mp4_state->hdr.height > 1088)) {
            loge("bad picture size %dx%d", mp4_state->hdr.width,
                 mp4_state->hdr.height);
            return -1;
        }

        err = decore_alloc(ref);
        if (err != DEC_OK)
            return err;
    }

    if ((mp4_state->preceding_vop_coding_type == B_VOP ||
         mp4_state->preceding_vop_coding_type == S_VOP ||
         mp4_state->hdr.shape != RECTANGULAR) &&
        mp4_show_bits(ld, 32) == STF_START_CODE) {
        mp4_get_bits(ld, 32); // stuffing_start_code
        while (mp4_show_bits(ld, 24) != 0x01)
            mp4_get_bits(ld, 8);
    }

    get_gop_hdr(ld, mp4_state);

    return DECORE_ACT_OK;
}

/**
 * Handle VOP header decoding, B-frame buffering, frame-manager creation and
 * frame acquisition.  Covers the decode_next_frame entry logic.
 *
 * Returns: DECORE_ACT_OK on success,
 *          DECORE_ACT_GOTO_RESTART to jump back to restart_decode,
 *          DECORE_ACT_RETURN_ZERO for early return 0,
 *          DECORE_ACT_NO_EMPTY_FRAME when no empty frame is available,
 *          or negative for error codes.
 */
static int decore_frame_handle_vop_header(reference_t *ref, struct mp4_state *mp4_state,
                                           mp4_stream_t *ld)
{
    int err, ret;

    if (!mp4_state->hdr.short_video_header) {
        err = get_vop_hdr(ld, mp4_state);
        if (err != 0) {
            int val = try_adjust_time_increment(ld, mp4_state);
            loge("Warning: Wrong time_increment or other error encountered in VOP header, decoding restarts\n");
            if (val)
                return DECORE_ACT_GOTO_RESTART;
            else if (err > 0)
                return err;
            else
                return DEC_BAD_FORMAT;
        }

        ret = ensure_frame_manager_created(mp4_state);
        if (ret < 0)
            return ret;
    }

    return DECORE_ACT_OK;
}

/**
 * Configure platform VLD and prefixed-stream history.
 */
static int decore_frame_setup_parse_state(struct mp4_state *mp4_state)
{
    // [prefix]
    if (mp4_state->hdr.prediction_type == I_VOP) {
        mp4_state->history_prefixed = mp4_state->prefixed ? 1 : 0;
    }

    init_platform_vld(mp4_state);

    return DECORE_ACT_OK;
}

/* The end-of-stream picture stays synchronous; a B is deferred only when it
 * takes a frame of its own. */
int mp4_job_deferred(const struct mp4_state *mp4_state)
{
    if (mp4_state->ctx->eos || !mp4_state->ctx->ref.ve_pipeline)
        return 0;

    if (mp4_state->hdr.prediction_type == B_VOP &&
        !mp4_state->ctx->ref.need_get_frame)
        return 0;

    return 1;
}

/* Mark the frame this picture decoded into as pending for the renderer. */
static void mp4_mark_pending(reference_t *ref, int render)
{
    int id = ref->ctx->decoder.rotmir_flag ? ref->cur_rotmir_id
                                              : ref->cur_frame_id;

    if (id < 0 || id >= MPEG4_FRAME_NUM) {
        static int logged;

        if (!logged) {
            logged = 1;
            logw("mpeg4: no frame for the display queue (id %d)", id);
        }
        return;
    }

    ref->frame_pending[id] = 1;
    ref->frame_render[id] = render ? 1 : 0;
    if (ref->ctx->decoder.rotmir_flag)
        ref->frame_pair[id] = ref->cur_frame_id;
}

/* Hand one pending frame to the renderer.  References stay in the pool until
 * a newer reference replaces them; everything else goes back at once. */
static void mp4_publish_frame(reference_t *ref, int f, int set_eos)
{
    struct frame_manager *fm = slot_manager(ref, f);
    int is_ref = (f == ref->fwd_frame_id || f == ref->bwd_frame_id);

    ref->frame_pending[f] = 0;
    if (set_eos && ref->frame_render[f])
        ref->frame[f]->mpp_frame.flags |= FRAME_FLAG_EOS;

    if (ref->frame_render[f])
        fm_decoder_frame_to_render(fm, ref->frame[f], 1);
    else
        fm_decoder_frame_to_render(fm, ref->frame[f], 0);   /* not shown */

    if (ref->ctx->decoder.rotmir_flag) {
        /* f is the rotated frame: put it back and render its source */
        int pair = ref->frame_pair[f];
        struct frame_manager *pfm;

        fm_decoder_put_frame(fm, ref->frame[f]);
        ref->frame_pair[f] = -1;
        if (pair >= 0 && ref->frame[pair]) {
            pfm = slot_manager(ref, pair);
            fm_decoder_frame_to_render(pfm, ref->frame[pair], 0);
            if (pair != ref->fwd_frame_id && pair != ref->bwd_frame_id)
                fm_decoder_put_frame(pfm, ref->frame[pair]);
        }
    } else if (!is_ref) {
        fm_decoder_put_frame(fm, ref->frame[f]);
    }
}

/*
 * Hand frames to the renderer in display order.  MPEG-4 codes anchors in
 * display order and a B pair after the anchor that follows it (I P B B), so a
 * B displays before the pending anchor and is published now, while an anchor
 * displays after all pending frames and is kept until the next anchor.
 *
 * Picture type and coded order are enough.  VOP time stamps are not reliable:
 * some encoders let vop_time_increment wrap without advancing
 * modulo_time_base (005_002_003_I: 0, 782, 1564, 2346, 143 ...), which stalled
 * the old exact-slot match until the frame pool ran dry.
 */
static void mp4_commit_render_frame(reference_t *ref, int prediction_type,
                                    int cur_frame_id, int cur_rotmir_id, int eos)
{
    int cur = ref->ctx->decoder.rotmir_flag ? cur_rotmir_id : cur_frame_id;
    int i, remaining;

    if (!ref->ctx->decoder.fm)
        return;

    if (prediction_type == B_VOP) {
        if (cur >= 0 && cur < MPEG4_FRAME_NUM && ref->frame_pending[cur])
            mp4_publish_frame(ref, cur, 0);
        if (!eos)
            return;
    } else {
        for (i = 0; i < MPEG4_FRAME_NUM; i++) {
            if (i == cur || !ref->frame[i] || !ref->frame_pending[i])
                continue;
            mp4_publish_frame(ref, i, 0);
        }
        if (!eos)
            return;
    }

    /* EOS: flush the rest, the last frame carries the flag */
    for (remaining = 0, i = 0; i < MPEG4_FRAME_NUM; i++)
        if (ref->frame[i] && ref->frame_pending[i])
            remaining++;
    for (i = 0; i < MPEG4_FRAME_NUM && remaining > 0; i++) {
        if (!ref->frame[i] || !ref->frame_pending[i])
            continue;
        remaining--;
        mp4_publish_frame(ref, i, remaining == 0);
    }
}

/* Reap the in flight job and run its deferred render commit. */
void ve_mpeg4_finish_pending(struct mpeg4_ctx *s)
{
    reference_t *ref;
    mp4_ve_job_t *job;

    if (NULL == s)
        return;

    ref = &s->ref;
    job = &ref->ve_job;

    if (!job->active)
        return;

    MP4_VE_TRACE("reap: deferred %d commit %d frame %d\n",
                 job->deferred, job->commit, job->cur_frame_id);

    ve_mpeg4_complete(s);

    if (job->commit) {
        mp4_commit_render_frame(ref, job->prediction_type, job->cur_frame_id,
                                job->cur_rotmir_id, job->eos);
        job->commit = 0;
    }

    /* a synchronous job is closed by the caller, which is right next to it */
    if (job->deferred)
        MPEG_TS_POST(MPEG_TS_ST(s));
}

/* Book the frame a submitted picture decoded into and stash its commit. */
static int decore_finish_picture(reference_t *ref, struct mp4_state *mp4_state)
{
    int need_render = check_frame_render_condition(ref, mp4_state);

    /* a picture that was not submitted is hidden and its frame kept */
    if (ref->ve_job.submit_failed) {
        loge("mpeg4: hiding the picture that was not submitted");
        need_render = 0;
        ref->need_get_frame = 1;
    } else {
        ref->need_get_frame = need_render ? 1 : 0;
    }

    if (need_render && ref->ctx->decoder.rotmir_flag && ref->cur_rotmir_id < 0) {
        loge("cur_rotmir_id shall not be less than zero!");
        return DECORE_ACT_GOTO_RESTART;
    }

    mp4_mark_pending(ref, need_render);

    /* only stash the commit for the job THIS picture kicked */
    if (ref->ve_job.active && ref->ve_job.kicked_now) {
        ref->ve_job.commit = 1;
        ref->ve_job.prediction_type = mp4_state->hdr.prediction_type;
        ref->ve_job.cur_frame_id = ref->cur_frame_id;
        ref->ve_job.cur_rotmir_id = ref->cur_rotmir_id;
        ref->ve_job.eos = ref->ctx->eos ? 1 : 0;
        MP4_VE_TRACE("pic %d commit stashed (frame %d)\n",
                     ref->ctx->dec_frame_num, ref->cur_frame_id);
    } else {
        MP4_VE_TRACE("pic %d commit inline (need_render %d active %d)\n",
                     ref->ctx->dec_frame_num, need_render, ref->ve_job.active);
        mp4_commit_render_frame(ref, mp4_state->hdr.prediction_type,
                                ref->cur_frame_id, ref->cur_rotmir_id,
                                ref->ctx->eos ? 1 : 0);
    }

    return DECORE_ACT_OK;
}

/* Take the frames for the parsed VOP; reap the previous job and retry once. */
static int decore_take_frames(reference_t *ref)
{
    int ret = acquire_decode_frames(ref);

    if (ret == DECORE_ACT_NO_EMPTY_FRAME) {
        ve_mpeg4_finish_pending(ref->ctx);
        ret = acquire_decode_frames(ref);
    }
    return ret;
}

/* Rotate the reference pair, submit the picture and book its result. */
static int decore_submit_picture(reference_t *ref, struct mp4_state *mp4_state, int deferred)
{
    mp4_update_frame_refs_commit(ref, mp4_state);
    submit_mp4_picture(ref, deferred);
    return decore_finish_picture(ref, mp4_state);
}

/* Process a coded VOP: parse, take its frame, submit and book the result. */
static int decore_frame_process_coded_vop(reference_t *ref, struct mp4_state *mp4_state)
{
    int deferred = mp4_job_deferred(mp4_state);
    int ret;

    /* a synchronous picture must not start while the previous job is in flight:
     * reap it first, so that job's tail is booked before this picture's BEGIN */
    if (!deferred)
        ve_mpeg4_finish_pending(ref->ctx);

    // 1. set header info regs
    if (mp4_state->hdr.vop_coded) {
        MP4_VE_TRACE("pic %d vop %d deferred %d\n", ref->ctx->dec_frame_num,
                     mp4_state->hdr.prediction_type, deferred);
        logi("Decoding Frame\n");
        MPEG_TS_BEGIN(MPEG_TS_ST(ref->ctx));     // software picture parse starts
        /* who kicked the job in flight, this picture or an older one */
        ref->ve_job.kicked_now = 0;
        mp4_update_frame_refs_early(mp4_state);
        if (get_mp4_picture(ref) != 0)
            return DECORE_ACT_GOTO_RESTART;

        ret = decore_take_frames(ref);
        if (ret == DECORE_ACT_NO_EMPTY_FRAME) {
            ref->pending_submit = 1;
            ref->pending_deferred = deferred;
            return DECORE_ACT_NO_EMPTY_FRAME;
        }
        if (ret < 0)
            return ret;

        return decore_submit_picture(ref, mp4_state, deferred);
    }

    loge("Rendering Last Frame (not coded)\n");
    /* the picture claims its display slot as well: nothing is handed over
     * for it, but the publish loop would wait for the slot forever */
    mp4_mark_pending(ref, 0);

    return DECORE_ACT_OK;
}

/* Book the finished picture as the previous VOP for the next parse. */
static void decore_book_picture_done(struct mp4_state *mp4_state)
{
    mp4_state->preceding_vop_coding_type = mp4_state->hdr.prediction_type;
    mp4_state->frame_ctr++;
}

/* Finish the VOP the previous call parsed but could not get a frame for. */
int decore_resume_picture(struct _reference *ref_)
{
    reference_t *ref = (reference_t *)ref_;
    struct mp4_state *mp4_state = ref->mp4_state;
    int ret = decore_take_frames(ref);

    if (ret == DECORE_ACT_NO_EMPTY_FRAME)
        return DECORE_ACT_NO_EMPTY_FRAME;
    if (ret < 0)
        return ret;

    ret = decore_submit_picture(ref, mp4_state, ref->pending_deferred);
    if (ret != DECORE_ACT_OK)
        return ret;

    ref->pending_submit = 0;
    /* the epilogue was skipped when the picture went pending */
    decore_book_picture_done(mp4_state);
    return DECORE_ACT_OK;
}

/**
 * Epilogue: update sequence counters, handle prefix search that may trigger
 * decoding the next frame in the same bitstream.
 *
 * Returns: DECORE_ACT_OK on success,
 *          DECORE_ACT_GOTO_NEXT_FRM to jump to decode_next_frame.
 */
static int decore_frame_epilogue(struct mp4_state *mp4_state, mp4_stream_t *ld)
{
    decore_book_picture_done(mp4_state);

    // [prefix]
    if ((mp4_state->userdata_codec_version >= 500) && mp4_state->history_prefixed) {
        while (8 * ld->bits.length - mp4_bit_pos(ld) >= 32) {
            if (mp4_show_bits(ld, 32) == VOP_START_CODE)
                return DECORE_ACT_GOTO_NEXT_FRM;
            else
                mp4_get_bits(ld, 1);

            if ((mp4_state->hdr.prediction_type == I_VOP) ||
                (ld->bits.length > (unsigned int)(mp4_state->hdr.width * mp4_state->hdr.height)))
                break; // stream length information wrong (buf fix for smart tree upstream filter)
        }
    }

    return DECORE_ACT_OK;
}

int decore_frame(reference_t *ref, unsigned char *stream, int length)
{
    struct mp4_state *mp4_state = ref->mp4_state;
    mp4_stream_t *ld = ref->ld;
    int ret;

    /* the enter trace without the parse one means a header or frame manager
     * stall, not a macroblock one */
    MP4_VE_TRACE("frame enter: %d bytes\n", length);

restart_decode:
    ret = decore_frame_init_bits(mp4_state, ld, stream, length);
    if (ret == DECORE_ACT_RETURN_ZERO)
        return 0;
    /* DEC_BAD_FORMAT is positive, so this must not be a "< 0" test */
    if (ret != DECORE_ACT_OK)
        return ret;

    ret = decore_frame_parse_headers(mp4_state, ld);
    if (ret != 0)
        return ret;

    ret = decore_frame_alloc_and_init_picture(ref, mp4_state, ld);
    /* DEC_MEMORY is 1, the same value as DECORE_ACT_RETURN_ZERO: without this
     * test an allocation failure would be taken for a handled frame and the
     * buffers it already released would be used by the decode below. */
    if (ret == DEC_MEMORY)
        return -1;
    if (ret == DECORE_ACT_RETURN_ZERO)
        return 0;
    if (ret < 0)
        return ret;

decode_next_frame:
    ret = decore_frame_handle_vop_header(ref, mp4_state, ld);
    if (ret == DECORE_ACT_GOTO_RESTART)
        goto restart_decode;
    if (ret == DECORE_ACT_RETURN_ZERO)
        return 0;
    if (ret < 0)
        return ret;

    ret = decore_frame_setup_parse_state(mp4_state);
    if (ret == DECORE_ACT_RETURN_ZERO)
        return 0;

    ret = decore_frame_process_coded_vop(ref, mp4_state);
    if (ret == DECORE_ACT_GOTO_RESTART)
        goto restart_decode;
    if (ret == DECORE_ACT_NO_EMPTY_FRAME)
        return DECORE_ACT_NO_EMPTY_FRAME;
    if (ret < 0)
        return ret;

    ret = decore_frame_epilogue(mp4_state, ld);
    if (ret == DECORE_ACT_GOTO_NEXT_FRM)
        goto decode_next_frame;

    return 0;
}

// frees dimension dependent buffers
int decore_dealloc(reference_t *ref)
{
    if (!ref->decoder_allocated)
        return DEC_INVALID_ARGUMENT;

    ref->decoder_allocated = 0;
    mp4_state_free(ref, ref->mp4_state);
    free_phy_buffer(ref);

    return DEC_OK;
}

// frees dimension independent buffers
int decore_release(reference_t *ref)
{
    mpp_free(ref->mp4_state);
    mpp_free(ref->ld);
    // mpp_free(ref);
    ref->mp4_state = NULL;
    ref->ld = NULL;

    return DEC_OK;
}

/* Only a frame picture that is not B/S rotates the reference pair. */
static int mp4_frame_refs_update_needed(reference_t *ref, struct mp4_state *mp4_state)
{
    if (get_current_field_type(ref, mp4_state) != FRAME)
        return 0;

    return mp4_state->hdr.prediction_type != B_VOP &&
           mp4_state->hdr.prediction_type != S_VOP;
}

/* Reference rotation, first half: publish finished frames, release the old
 * forward reference and advance fwd.  Runs before the picture is parsed. */
static void mp4_update_frame_refs_early(struct mp4_state *_mp4_state)
{
    struct mp4_state *mp4_state = _mp4_state;
    reference_t *ref = &_mp4_state->ctx->ref;
    int i;

    if (!mp4_frame_refs_update_needed(ref, mp4_state))
        return;

    /* The picture before this anchor may still be in flight (a deferred B):
     * publish it before the pending anchor, or the two swap in display
     * order. */
    ve_mpeg4_finish_pending(ref->ctx);

    for (i = 0; i < MPEG4_FRAME_NUM; i++) {
        if (ref->frame[i] && ref->frame_pending[i])
            mp4_publish_frame(ref, i, 0);
    }

    /* only the older reference goes back: the B pair before the next anchor
     * still predicts from the reference before the I */
    if (ref->fwd_frame_id >= 0 && ref->fwd_frame_id < MPEG4_FRAME_NUM &&
        ref->frame[ref->fwd_frame_id]) {
        fm_decoder_put_frame(slot_manager(ref, ref->fwd_frame_id), ref->frame[ref->fwd_frame_id]);
    }
    ref->fwd_frame_id = ref->bwd_frame_id;
}

/* Reference rotation, second half: the frame taken after the parse becomes
 * the new backward reference. */
static void mp4_update_frame_refs_commit(reference_t *ref, struct mp4_state *mp4_state)
{
    if (!mp4_frame_refs_update_needed(ref, mp4_state))
        return;

    ref->bwd_frame_id = ref->cur_frame_id;
}

/*
 * Write mb_type and q_scale to mb_cfg buffer, return updated len.
 * Extracted as common tail shared by all set_*_mbinfo functions.
 */
static int write_mb_cfg_header(int len, const reg_mpeg_mb_type *mb_type,
			       const struct mp4_state *mp4_state)
{
	uint32_t *pVal;

	pVal = (uint32_t *)mb_type;
	mp4_state->ctx->ref.cur_mb_cfg_ptr[len++] = *pVal;

	reg_quant_param q_scale = {0};
	q_scale.quant_scale_code = mp4_state->hdr.quantizer;
	q_scale.q_scale_type = mp4_state->hdr.quant_type;
	pVal = (uint32_t *)&q_scale;
	mp4_state->ctx->ref.cur_mb_cfg_ptr[len++] = *pVal;

	return len;
}

/*
 * Write forward MC register block (ref_idx, pred_size, pred_mode,
 * 5×FRAME_IDX, Y_MV[0..3], C_MV[0..3]), return updated len.
 */
static int write_fwd_mv_regs(struct mpeg4_ctx *s, int len,
			     const reg_ref_idx *ref_idx,
			     const reg_pred_size *pred_size,
			     const reg_pred_mode *pred_mode,
			     const reg_mb_mv *mb_mv,
			     const reg_mb_mv *mb_mv_c)
{
	uint32_t *pVal;

	/* MB_FWD_IDX */
	pVal = (uint32_t *)ref_idx;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	/* PRED_SIZE */
	pVal = (uint32_t *)pred_size;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	/* PRED_MODE */
	pVal = (uint32_t *)pred_mode;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	/* FRAME_IDX × 5 */
	for (int i = 0; i < 5; i++)
		s->ref.cur_mb_cfg_ptr[len++] = i;
	/* Y_MV[0..3] */
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&mb_mv[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}
	/* C_MV[0..3] */
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&mb_mv_c[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}

	return len;
}

/*
 * Write bidirectional (fwd+bwd) MV register block.
 * Extracted from mp4_set_bvop_mbinfo to reduce cyclomatic complexity.
 */
static int write_bidir_mv_regs(struct mpeg4_ctx *s, int len,
			       const reg_ref_idx *fwd_ref_idx,
			       const reg_ref_idx *bwd_ref_idx,
			       const reg_pred_size *pred_size,
			       const reg_pred_mode *pred_mode,
			       const reg_mb_mv *fwd_mv,
			       const reg_mb_mv *bwd_mv,
			       const reg_mb_mv *fwd_mv_c,
			       const reg_mb_mv *bwd_mv_c)
{
	uint32_t *pVal;

	pVal = (uint32_t *)fwd_ref_idx;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	pVal = (uint32_t *)bwd_ref_idx;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	pVal = (uint32_t *)pred_size;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	pVal = (uint32_t *)pred_mode;
	s->ref.cur_mb_cfg_ptr[len++] = *pVal;

	for (int i = 0; i < 5; i++)
		s->ref.cur_mb_cfg_ptr[len++] = i;

	/* the engine reads the vectors grouped by direction (luma, chroma), the
	 * order mpeg12's mc_info writes: interleaved, a backward only macroblock
	 * gets the forward chroma MV as its backward luma one */
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&fwd_mv[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&fwd_mv_c[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&bwd_mv[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}
	for (int i = 0; i < 4; i++) {
		pVal = (uint32_t *)&bwd_mv_c[i];
		s->ref.cur_mb_cfg_ptr[len++] = *pVal;
	}

	return len;
}

/*
 * Fill inter4v motion vectors from mp4_state->mv array.
 * Extracted as pure data computation (no side effects).
 */
static void fill_inter4v_mvs(const struct mp4_state *mp4_state,
			     const reference_t *ref,
			     int mb_xpos, int mb_ypos,
			     reg_mb_mv *mb_mv, reg_mb_mv *mb_mv_c)
{
	int idx = (mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1;

	for (int blk = 0; blk < 4; blk++) {
		mb_mv[blk].mv_x = mp4_state->mv[idx][blk].x;
		mb_mv[blk].mv_y = mp4_state->mv[idx][blk].y;
		mb_mv_c[blk].mv_x = ref->fwd_mv_c[0][0];
		mb_mv_c[blk].mv_y = ref->fwd_mv_c[0][1];
	}
}

/*
 * The 16 threshold was measured against the libgcc call (the two broke even
 * near 13 non zero coefficients per block).  The lookup makes the mask walk
 * ~25 cycles per coefficient cheaper, so the crossover moved up and this
 * threshold is now on the safe side; re-measure before raising it.
 */
#define MP4_COEFF_SCAN_THRESHOLD 16

/* lowest set bit of a non zero 64 bit mask */
#define MP4_CTZ64_K  0x03f79d71b4cb0a89ULL
static const unsigned char mp4_ctz64_tab[64] = {
     0,  1, 48,  2, 57, 49, 28,  3, 61, 58, 50, 42, 38, 29, 17,  4,
    62, 55, 59, 36, 53, 51, 43, 22, 45, 39, 33, 30, 24, 18, 12,  5,
    63, 47, 56, 27, 60, 41, 37, 16, 54, 35, 52, 21, 44, 32, 23, 11,
    46, 26, 40, 15, 34, 20, 31, 10, 25, 14, 19,  9, 13,  8,  7,  6
};

static inline int mp4_ctz64(unsigned long long mask)
{
    unsigned long long low = mask & (~mask + 1);

    return mp4_ctz64_tab[(low * MP4_CTZ64_K) >> 58];
}

/* hdr.mba indexes both the per macroblock tables and mb_cfg_info_list */
static inline int mb_cfg_index_valid(const struct mp4_state *mp4_state)
{
    return mp4_state->hdr.mba >= 0 && mp4_state->hdr.mba < mp4_state->hdr.mba_size;
}

static void config_mb_coeffs(struct mp4_state *mp4_state)
{
    int len;

    if (!mb_cfg_index_valid(mp4_state))
        return;

    len = mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len;
    uint32_t *ptr = mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].ptr;

    for (int i = 0; i < 6; i++) {
        uint32_t base = TQ_COEFF_ACCESS | TQ_COEFF_WRITE | TQ_COEFF_ADDR(64 * i);
        int coded = mp4_state->hdr.cbp & (1 << (5 - i));
        unsigned long long mask;

        if (!coded)
            continue;

        if (mp4_state->nz_count[i] > MP4_COEFF_SCAN_THRESHOLD) {
            /* dense block: even with the cheap lookup, walking a mask with
             * this many set bits is more work than scanning the 64 entries */
            for (int j = 0; j < 64; j++) {
                short v = mp4_state->mpeg_coef_matrix[i][j];

                if (v)
                    ptr[len++] = base | TQ_COEFF_ADDR(j) | TQ_COEFF_DATA(v);
            }
            continue;
        }

        /* sparse block: walk the non zero coefficients instead of scanning all
         * 64 entries.  The lookup yields the lowest set bit first, so the
         * entries are still emitted in ascending order.  For intra blocks the
         * mask also holds the DC and the AC prediction row/column, so the
         * matrix value has to be tested before it is emitted */
        mask = mp4_state->nz_mask[i];
        while (mask) {
            int j = mp4_ctz64(mask);
            short v;

            mask &= mask - 1;
            v = mp4_state->mpeg_coef_matrix[i][j];
            if (!v)
                continue;

            ptr[len++] = base | TQ_COEFF_ADDR(j) | TQ_COEFF_DATA(v);
        }
    }
    mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len = len;
}

/*
 * Write the non zero coefficients of one block straight into the macroblock's
 * mb_cfg slot, which the parser has already reserved (mp4_set_mb_info_early).
 * The values are final here (the intra DC/AC prediction has run), so the
 * mpeg_save_mb_coeff() + config_mb_coeffs() round trip is not needed, and the
 * words come out in ascending position order just as it used to produce.
 *
 * Which positions to look at comes from nz_mask; a dense block (nz_count above
 * MP4_COEFF_SCAN_THRESHOLD) keeps the 64 entry scan.  For intra blocks the mask
 * is a superset, hence the value test.
 */
void mpeg_emit_mb_coeff(struct mp4_state *mp4_state, short *block, int block_num)
{
    if (!mb_cfg_index_valid(mp4_state))
        return;

    int len = mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len;
    uint32_t *ptr = mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].ptr;
    uint32_t base = TQ_COEFF_ACCESS | TQ_COEFF_WRITE | TQ_COEFF_ADDR(64 * block_num);
    unsigned long long mask = mp4_state->nz_mask[block_num];

    if (mp4_state->nz_count[block_num] > MP4_COEFF_SCAN_THRESHOLD) {
        /* dense block: walk all 64 positions */
        for (int pos = 0; pos < 64; pos++) {
            if (!block[pos])
                continue;

            ptr[len++] = base | TQ_COEFF_ADDR(pos) | TQ_COEFF_DATA(block[pos]);
        }
    } else {
        /* mp4_nz_intra_narrow() has made the mask exact: every set bit is a
         * DC/AC prediction position that stayed non zero, or a decoded
         * coefficient (decoded levels are never zero) */
        while (mask) {
            int pos = mp4_ctz64(mask);

            mask &= mask - 1;
            ptr[len++] = base | TQ_COEFF_ADDR(pos) | TQ_COEFF_DATA(block[pos]);
        }
    }

    mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len = len;
}

static int is_last_mb(struct mp4_state *mp4_state, int mb_x, int mb_y)
{
    if (mb_x == (mp4_state->hdr.mb_xsize - 1) && mb_y == (mp4_state->hdr.mb_ysize - 1))
        return 1;

    return 0;
}

static void write_mb_info_header(struct mp4_state *mp4_state, int mb_x, int mb_y)
{
    reference_t *ref = &mp4_state->ctx->ref;
    int cbp = mp4_state->hdr.cbp;
    uint32_t *pVal;

    if (!mb_cfg_index_valid(mp4_state))
        return;

    mb_info_header header = {0};
    header.cbp_num = ((cbp >> 5) & 1) + ((cbp >> 4) & 1) + ((cbp >> 3) & 1) + ((cbp >> 2) & 1) + ((cbp >> 1) & 1) + ((cbp >> 0) & 1);

    if (mp4_state->hdr.mb_intra)
        header.mb_type = 0;
    else if (mp4_state->hdr.mb_fwd_mc && !mp4_state->hdr.mb_bwd_mc)
        header.mb_type = 1;
    else
        header.mb_type = 2;

    header.mb_x = mb_x;
    header.mb_y = mb_y;

    header.last_mb = is_last_mb(mp4_state, mb_x, mb_y);
    header.data_length_bytes = (ref->mb_cfg_info_list[mp4_state->hdr.mba].len - 1);
    pVal = (uint32_t *)&header;
    ref->mb_cfg_info_list[mp4_state->hdr.mba].ptr[0] = *pVal;
    /* on an overflow the slot lives in the scratch sink, do not move the
     * parser's position (the picture is dropped on submit) */
    if (!ref->mb_cfg_overflow)
        ref->cur_mb_cfg_ptr += ref->mb_cfg_info_list[mp4_state->hdr.mba].len;

#ifdef MPEG4_DUMP_ENABLE
    fprintf(mp4_state->ctx->fp_mb_cfg_data, "intra: %d, fwd_mc: %d, bwd_mc: %d\n", mp4_state->hdr.mb_intra, mp4_state->hdr.mb_fwd_mc,
            mp4_state->hdr.mb_bwd_mc);
    fprintf(mp4_state->ctx->fp_mb_cfg_data, "mb_type: %d, last: %d, header.data_length_bytes: %d\n", header.mb_type, header.last_mb,
            header.data_length_bytes);

    fprintf(mp4_state->ctx->fp_mb_cfg_data, "cur_mb_addr: %d, cfg_data offset: 0x%lx, len: %d\n", mp4_state->hdr.mba,
            (ref->mb_cfg_info_list[mp4_state->hdr.mba].ptr - ref->mb_cfg_data) * 4,
            ref->mb_cfg_info_list[mp4_state->hdr.mba].len);

    fprintf(mp4_state->ctx->fp_mb_info, "cur_mb_addr: %d, cfg_data offset: 0x%lx, len: %d\n", mp4_state->hdr.mba,
            (ref->mb_cfg_info_list[mp4_state->hdr.mba].ptr - ref->mb_cfg_data) * 4,
            ref->mb_cfg_info_list[mp4_state->hdr.mba].len);
#endif
}

// there is a DC coeff in intra 8x8 block at least,
// so cbp must be 0x3f in this cases
void change_cbp_intra(struct mp4_state *mp4_state)
{
    if (((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) &&
        !mp4_state->hdr.h263_aic) { // see 6.2.1 14496-2
        if (mp4_state->hdr.short_video_header == 1)
            mp4_state->hdr.cbp = 0x3f;
        else if (mp4_state->hdr.use_intra_dc_vlc == 1)
            mp4_state->hdr.cbp = 0x3f;

        if (!mp4_state->hdr.short_video_header)
            mp4_state->hdr.cbp = 0x3f;
    }
}
// set macroblock level information
/*
 * Reserve the macroblock's mb_cfg slot and write its descriptors, from the
 * macroblock parser right after the header/MV part.  They have to be in place
 * before the blocks are parsed, because the blocks then append their own
 * coefficient words and mpeg_coef_matrix is skipped (see mb_cfg_early).
 *
 * The builders call change_cbp_intra(), which rewrites the coded cbp: callers
 * keep the coded one for the block loop, the header word is written later with
 * the corrected one.
 */
void mp4_set_mb_info_early(struct mp4_state *mp4_state)
{
    if (!mb_cfg_index_valid(mp4_state))
        return;

    /* the descriptor build happens here and not in mp4_set_mb_info(), so this
     * is where the MBINFO interval starts and ends (mp4_set_mb_info() runs
     * after the block loop and would charge that to MBINFO as well) */
    MPEG_TS_TAB_T0(&mp4_state->ctx->tstat);

    // reserve 1 data space for mb_cfg header
    mb_cfg_reserve_slot(mp4_state);

    switch (mp4_state->hdr.prediction_type) {
    case I_VOP:
        mp4_set_ivop_mbinfo(mp4_state);
        break;
    case P_VOP:
        mp4_set_pvop_mbinfo(mp4_state);
        break;
    }
    MPEG_TS_TAB_ACC(&mp4_state->ctx->tstat, MPEG_TS_TAB_MBINFO);

    mp4_state->mb_cfg_early = 1;
}

void mp4_set_mb_info(struct mp4_state *_mp4_state)
{
    int mb_x, mb_y;
    struct mp4_state *mp4_state = _mp4_state;

    if (!mb_cfg_index_valid(mp4_state))
        return;

    // calaculat MB coordinate
    mb_x = mp4_state->hdr.mba % mp4_state->hdr.mb_xsize;
    mb_y = mp4_state->hdr.mba / mp4_state->hdr.mb_xsize;

    /* MBINFO is the descriptor build, and on the early path that build already
     * ran in mp4_set_mb_info_early(), where it was armed and booked - so here
     * the mark only has to be moved past the block loop, or the COEFFS and
     * HEADER accruals below would inherit it.  On the other paths the whole
     * build happens here, between the arm and the book.  Either way exactly one
     * arm per macroblock, which is what the sampling scale assumes. */
    if (!mp4_state->mb_cfg_early) {
        MPEG_TS_TAB_T0(&_mp4_state->ctx->tstat);

        // reserve 1 data space for mb_cfg header
        mb_cfg_reserve_slot(mp4_state);

        // 1. save mb info regs to mb_cfg data
        switch (mp4_state->hdr.prediction_type) {
        case I_VOP:
            mp4_set_ivop_mbinfo(mp4_state);
            break;
        case P_VOP:
            mp4_set_pvop_mbinfo(mp4_state);
            break;
        case B_VOP:
            mp4_set_bvop_mbinfo(mp4_state);
            break;
        case S_VOP:
            mp4_set_svop_mbinfo(mp4_state);
            break;
        }
        MPEG_TS_TAB_ACC(&_mp4_state->ctx->tstat, MPEG_TS_TAB_MBINFO);
    } else {
        MPEG_TS_TAB_REARM(&_mp4_state->ctx->tstat);
    }

#ifdef MPEG4_DUMP_ENABLE
    char name[4][16] = {"I", "P", "B", "S"};
    fprintf(_mp4_state->ctx->fp_mb_info, "  VOP type: %s\n", name[mp4_state->hdr.prediction_type]);

    fprintf(_mp4_state->ctx->fp_mb_info, "  not_coded: %d, dct_type: %d, cbp: 0x%x\n", mp4_state->hdr.not_coded, mp4_state->hdr.dct_type,
            mp4_state->hdr.cbp);

    fprintf(_mp4_state->ctx->fp_mb_info, "  q_scale: %d, q_scale_type: %d\n", mp4_state->hdr.quantizer, mp4_state->hdr.quant_type);

    if (!mp4_state->hdr.not_coded) {
        // derived_mb_type information
        fprintf(_mp4_state->ctx->fp_mb_info, "  mb_type: %s\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
    }
#endif

    // 2. config mb coeffs: already emitted by the block parser when the
    //    descriptors were written early (see mp4_set_mb_info_early)
    if (!mp4_state->mb_cfg_early)
        config_mb_coeffs(mp4_state);
    MPEG_TS_TAB_ACC(&_mp4_state->ctx->tstat, MPEG_TS_TAB_COEFFS);

    // 3. mb_cfg header: the descriptor builders have already corrected the cbp
    //    on the early path, on the other paths they run above
    write_mb_info_header(mp4_state, mb_x, mb_y);
    MPEG_TS_TAB_ACC(&_mp4_state->ctx->tstat, MPEG_TS_TAB_HEADER);

    mp4_state->mb_cfg_early = 0;
}

static void mp4_set_ivop_mbinfo(struct mp4_state *_mp4_state)
{
    struct mp4_state *mp4_state = _mp4_state;
    int len = 1;

    if ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) {
        mp4_state->hdr.mb_intra = 1;
        mp4_state->hdr.mb_fwd_mc = 0;
        mp4_state->hdr.mb_bwd_mc = 0;

        change_cbp_intra(mp4_state);

        reg_mpeg_mb_type val = {0};
        val.dct_type = mp4_state->hdr.dct_type;
        val.mb_cbp = mp4_state->hdr.cbp;
        val.mpeg_intra = 1;
        len = write_mb_cfg_header(len, &val, mp4_state);

        _mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len = len;
    } else {
        loge("====> stuffing mb, how to deal with it");

        mp4_state->hdr.mb_intra = 1;
        mp4_state->hdr.mb_fwd_mc = 0;
        mp4_state->hdr.mb_bwd_mc = 0;

        reg_mpeg_mb_type val = {0};
        val.dct_type = mp4_state->hdr.dct_type;
        // only have cbp for c component
        val.mb_cbp = mp4_state->hdr.cbpc;
        val.mpeg_intra = 1;
        len = write_mb_cfg_header(len, &val, mp4_state);
        _mp4_state->ctx->ref.mb_cfg_info_list[mp4_state->hdr.mba].len = len;

    }
}

static void mp4_set_pvop_mbinfo(struct mp4_state *_mp4_state)
{
    reference_t *ref = &_mp4_state->ctx->ref;
    struct mp4_state *mp4_state = _mp4_state;
    int mb_xpos = mp4_state->hdr.mba % mp4_state->mb_width;
    int mb_ypos = mp4_state->hdr.mba / mp4_state->mb_width;
    int len = 1;
    reg_mpeg_mb_type mb_type = {0};
    reg_ref_idx ref_idx = {0};
    reg_mb_mv mb_mv[4] = {0};
    reg_mb_mv mb_mv_c[4] = {0};
    reg_pred_size pred_size = {0};
    reg_pred_mode pred_mode = {0};

    if (!mp4_state->hdr.not_coded) {
        if ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) { // 3, 4
            mp4_state->hdr.mb_intra = 1;
            mp4_state->hdr.mb_fwd_mc = 0;
            mp4_state->hdr.mb_bwd_mc = 0;

            change_cbp_intra(mp4_state);

            mb_type.mpeg_intra = 1;
            mb_type.dct_type = mp4_state->hdr.dct_type;
            mb_type.mb_cbp = mp4_state->hdr.cbp;
            mb_type.mb_field_mc_flag = 0;

#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  %s, intra\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
#endif
        } else if ((mp4_state->hdr.derived_mb_type == INTER) || (mp4_state->hdr.derived_mb_type == INTER_Q)) { // 0, 1
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 0;

            if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.cbp != 0))
                mb_type.dct_type = mp4_state->hdr.dct_type;
            else
                mb_type.dct_type = 0;
            mb_type.mb_cbp = mp4_state->hdr.cbp;
            mb_type.mb_field_mc_flag = 0;

            mb_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].x;
            mb_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].y;
            mb_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
            mb_mv_c[0].mv_y = ref->fwd_mv_c[0][1];

            pred_mode.pred_mode_blk0 = 1;
            pred_mode.pred_mode_blk1 = 1;
            pred_mode.pred_mode_blk2 = 1;
            pred_mode.pred_mode_blk3 = 1;

            if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.field_prediction == 1)) {
                mb_type.mb_field_mc_flag = 1;
                // field mv should div2 (right shift 1 bit) here
                mb_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].x;
                mb_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].y >> 1;
                mb_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_mv_c[0].mv_y = ref->fwd_mv_c[0][1] >> 1;
                mb_mv[2].mv_x = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].x;
                mb_mv[2].mv_y = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].y >> 1;
                mb_mv_c[2].mv_x = ref->fwd_mv_c[1][0];
                mb_mv_c[2].mv_y = ref->fwd_mv_c[1][1] >> 1;

                ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                ref_idx.bot_field_blk0 = mp4_state->hdr.forward_top_field_reference;
                ref_idx.bot_field_blk2 = mp4_state->hdr.forward_bottom_field_reference;

                pred_size.pred_size_blk0 = 1;
                pred_size.pred_size_blk2 = 1;
#ifdef MPEG4_DUMP_ENABLE
                fprintf(_mp4_state->ctx->fp_mb_info, "  field_pred, 16x8 pred size\n");
                fprintf(_mp4_state->ctx->fp_mb_info, "  ref_idx: %d\n", ref->fwd_frame_id);
                fprintf(_mp4_state->ctx->fp_mb_info, "  mb(%d %d), mv0(%x, %x)\n", mb_xpos, mb_ypos, mb_mv[0].mv_x, mb_mv[0].mv_y);
                fprintf(_mp4_state->ctx->fp_mb_info, "  mv2(%x, %x)\n", mb_mv[2].mv_x, mb_mv[2].mv_y);
#endif
            } else {
#ifdef MPEG4_DUMP_ENABLE
                    fprintf(_mp4_state->ctx->fp_mb_info, "  frame_pred\n");
                    fprintf(_mp4_state->ctx->fp_mb_info, "  ref_idx: %d\n", ref->fwd_frame_id);
                    fprintf(_mp4_state->ctx->fp_mb_info, "  mv0(%x, %x)\n", mb_mv[0].mv_x, mb_mv[0].mv_y);
#endif
                mb_type.mb_field_mc_flag = 0;
                ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                pred_size.pred_size_blk0 = 0;
            }
        } else if (mp4_state->hdr.derived_mb_type == INTER4V) { // 2
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 0;

            pred_mode.pred_mode_blk0 = 1;
            pred_mode.pred_mode_blk1 = 1;
            pred_mode.pred_mode_blk2 = 1;
            pred_mode.pred_mode_blk3 = 1;

            pred_size.pred_size_blk0 = 3;
            pred_size.pred_size_blk1 = 3;
            pred_size.pred_size_blk2 = 3;
            pred_size.pred_size_blk3 = 3;

            mb_type.mb_field_mc_flag = 0;
            mb_type.mb_cbp = mp4_state->hdr.cbp;
            if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.cbp != 0))
                mb_type.dct_type = mp4_state->hdr.dct_type;
            else
                mb_type.dct_type = 0;

            ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
            ref_idx.ref_idx_blk1 = ref->fwd_frame_id;
            ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
            ref_idx.ref_idx_blk3 = ref->fwd_frame_id;
            fill_inter4v_mvs(mp4_state, ref, mb_xpos, mb_ypos,
                     mb_mv, mb_mv_c);

#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  %s, fwd-pred, inter4v\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
            fprintf(_mp4_state->ctx->fp_mb_info, "  cbp: %x, dct_type: %d\n", mb_type.mb_cbp, mb_type.dct_type);
            fprintf(_mp4_state->ctx->fp_mb_info, "  ref_idx: %d\n", ref->fwd_frame_id);
            fprintf(_mp4_state->ctx->fp_mb_info, "  mv0(%x, %x)\n", mb_mv[0].mv_x, mb_mv[0].mv_y);
            fprintf(_mp4_state->ctx->fp_mb_info, "  mv1(%x, %x)\n", mb_mv[1].mv_x, mb_mv[1].mv_y);
            fprintf(_mp4_state->ctx->fp_mb_info, "  mv2(%x, %x)\n", mb_mv[2].mv_x, mb_mv[2].mv_y);
            fprintf(_mp4_state->ctx->fp_mb_info, "  mv3(%x, %x)\n", mb_mv[3].mv_x, mb_mv[3].mv_y);
#endif
        } else if (mp4_state->hdr.derived_mb_type == 5) { // H.263 inter4v+q
            /* not parsed by the H.263 path yet: set a defined state instead of
             * reusing the previous macroblock's */
            loge("mpeg4: unsupported mb_type 5 in P-VOP");
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 0;
            mb_type.mb_field_mc_flag = 0;
            mb_type.mb_cbp = 0;
        }
    } else { // not_coded MB in P-VOP
        mp4_state->hdr.mb_intra = 0;
        mp4_state->hdr.mb_fwd_mc = 1;
        mp4_state->hdr.mb_bwd_mc = 0;

        mb_type.mb_field_mc_flag = 0;
        mb_type.mb_cbp = 0;
        mb_type.dct_type = 0;

        pred_mode.pred_mode_blk0 = 1;
        pred_mode.pred_mode_blk1 = 1;
        pred_mode.pred_mode_blk2 = 1;
        pred_mode.pred_mode_blk3 = 1;

        ref_idx.ref_idx_blk0 = ref->fwd_frame_id;

        // MVs should be zero for not_coded MB
        mb_mv[0].mv_x = 0;
        mb_mv[0].mv_y = 0;
#ifdef MPEG4_DUMP_ENABLE
        fprintf(_mp4_state->ctx->fp_mb_info, "  not_coded MB, fwd-pred, mv(0, 0)\n");
#endif
    }

    len = write_mb_cfg_header(len, &mb_type, mp4_state);

    if (mp4_state->hdr.mb_fwd_mc) {
        reg_mb_mv mv_arr[4] = { mb_mv[0], mb_mv[1], mb_mv[2], mb_mv[3] };
        reg_mb_mv mv_c_arr[4] = { mb_mv_c[0], mb_mv_c[1], mb_mv_c[2], mb_mv_c[3] };
        len = write_fwd_mv_regs(_mp4_state->ctx, len, &ref_idx, &pred_size, &pred_mode,
                    mv_arr, mv_c_arr);
    }

    ref->mb_cfg_info_list[mp4_state->hdr.mba].len = len;
}

static void mp4_set_bvop_mbinfo(struct mp4_state *_mp4_state)
{
    reference_t *ref = &_mp4_state->ctx->ref;
    struct mp4_state *mp4_state = _mp4_state;
    int mb_xpos = mp4_state->hdr.mba % mp4_state->mb_width;
    int mb_ypos = mp4_state->hdr.mba / mp4_state->mb_width;
    reg_mpeg_mb_type mb_type = {0};
    reg_ref_idx fwd_ref_idx = {0};
    reg_ref_idx bwd_ref_idx = {0};
    reg_mb_mv mb_fwd_mv[4] = {{0}, {0}, {0}, {0}};
    reg_mb_mv mb_bwd_mv[4] = {{0}, {0}, {0}, {0}};
    reg_mb_mv mb_fwd_mv_c[4] = {{0}, {0}, {0}, {0}};
    reg_mb_mv mb_bwd_mv_c[4] = {{0}, {0}, {0}, {0}};
    reg_pred_size pred_size = {0};
    reg_pred_mode pred_mode = {0};
    int len = 1;

    pred_mode.pred_mode_blk0 = 3;
    pred_mode.pred_mode_blk1 = 3;
    pred_mode.pred_mode_blk2 = 3;
    pred_mode.pred_mode_blk3 = 3;

    mb_type.mb_cbp = mp4_state->hdr.cbp;
    if (mp4_state->hdr.interlaced == 1)
        mb_type.dct_type = mp4_state->hdr.dct_type;
    else
        mb_type.dct_type = 0;

    if ((mp4_state->codedmap[mb_ypos * mp4_state->codedmap_stride + mb_xpos] != 1) || // co_located_not_coded
        (mp4_state->hdr.old_prediction_type == S_VOP)) {
        if (mp4_state->hdr.modb != MODB_1) {
            switch (mp4_state->hdr.mb_type) {
            case MB_TYPE_1: // direct
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 1;

#ifdef MPEG4_DUMP_ENABLE
                fprintf(_mp4_state->ctx->fp_mb_info, "  direct mode, bi-pred\n");
                fprintf(_mp4_state->ctx->fp_mb_info, "  cbp: %x, dct_type: %d\n", mp4_state->hdr.cbp, (int)mb_type.dct_type);
                for (int i = 0; i < 8; i++) {
                    fprintf(_mp4_state->ctx->fp_mb_info, "  direct_mv%d(%d, %d)\n", i, mp4_state->mp4_direct_mv[i][0], mp4_state->mp4_direct_mv[i][1]);
                }
#endif
                // in DIRECT mode, prediction mode ( interlaced/frame or progressive/field ) is determined
                // by prediction mode of co-located macroblock.
                if ((mp4_state->hdr.interlaced) &&
                    (mp4_state->fieldpredictedmap[(mb_ypos + 1) * mp4_state->fieldpredictedmap_stride + mb_xpos + 1] == 1)) {
                    // 16x8 block size
                    pred_size.pred_size_blk0 = 1;
                    pred_size.pred_size_blk2 = 1;

                    mb_type.mb_field_mc_flag = 1;
                    // forward top field
                    mb_fwd_mv[0].mv_x = mp4_state->mp4_direct_mv[0][0];
                    mb_fwd_mv[0].mv_y = mp4_state->mp4_direct_mv[0][1] >> 1;
                    mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                    mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1] >> 1;

                    // forward bottom field
                    mb_fwd_mv[2].mv_x = mp4_state->mp4_direct_mv[2][0];
                    mb_fwd_mv[2].mv_y = mp4_state->mp4_direct_mv[2][1] >> 1;
                    mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[1][0];
                    mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[1][1] >> 1;
                    // backward top field
                    mb_bwd_mv[0].mv_x = mp4_state->mp4_direct_mv[1][0];
                    mb_bwd_mv[0].mv_y = mp4_state->mp4_direct_mv[1][1] >> 1;
                    mb_bwd_mv_c[0].mv_x = ref->bwd_mv_c[0][0];
                    mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1] >> 1;
                    // backward bottom field
                    mb_bwd_mv[2].mv_x = mp4_state->mp4_direct_mv[3][0];
                    mb_bwd_mv[2].mv_y = mp4_state->mp4_direct_mv[3][1] >> 1;
                    mb_bwd_mv_c[2].mv_x = ref->bwd_mv_c[1][0];
                    mb_bwd_mv_c[2].mv_y = ref->bwd_mv_c[1][1] >> 1;

                    // forward ref idx
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk0 = mp4_state->fieldrefmap[2 * mb_xpos + mb_ypos * mp4_state->fieldrefmap_stride];
                    fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk2 = mp4_state->fieldrefmap[2 * mb_xpos + mb_ypos * mp4_state->fieldrefmap_stride + 1];
                    // backward ref idx
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk0 = 0;
                    bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk2 = 1;
                } else {
                    // 8x8 block size
                    pred_size.pred_size_blk0 = 3;
                    pred_size.pred_size_blk1 = 3;
                    pred_size.pred_size_blk2 = 3;
                    pred_size.pred_size_blk3 = 3;

                    // forward ref idx
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                    fwd_ref_idx.ref_idx_blk1 = ref->fwd_frame_id;
                    fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                    fwd_ref_idx.ref_idx_blk3 = ref->fwd_frame_id;

                    // backward ref idx
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                    bwd_ref_idx.ref_idx_blk1 = ref->bwd_frame_id;
                    bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                    bwd_ref_idx.ref_idx_blk3 = ref->bwd_frame_id;

                    // Y0, Y1, Y2, Y3 blocks' forward motion vectors
                    mb_fwd_mv[0].mv_x = mp4_state->mp4_direct_mv[0][0];
                    mb_fwd_mv[0].mv_y = mp4_state->mp4_direct_mv[0][1];
                    mb_fwd_mv[1].mv_x = mp4_state->mp4_direct_mv[1][0];
                    mb_fwd_mv[1].mv_y = mp4_state->mp4_direct_mv[1][1];
                    mb_fwd_mv[2].mv_x = mp4_state->mp4_direct_mv[2][0];
                    mb_fwd_mv[2].mv_y = mp4_state->mp4_direct_mv[2][1];
                    mb_fwd_mv[3].mv_x = mp4_state->mp4_direct_mv[3][0];
                    mb_fwd_mv[3].mv_y = mp4_state->mp4_direct_mv[3][1];

                    // C use the same mv
                    mb_fwd_mv_c[0].mv_x = mb_fwd_mv_c[1].mv_x = mb_fwd_mv_c[2].mv_x = mb_fwd_mv_c[3].mv_x = ref->fwd_mv_c[0][0];
                    mb_fwd_mv_c[0].mv_y = mb_fwd_mv_c[1].mv_y = mb_fwd_mv_c[2].mv_y = mb_fwd_mv_c[3].mv_y = ref->fwd_mv_c[0][1];

                    // Y0, Y1, Y2, Y3 blocks' backward motion vectors
                    mb_bwd_mv[0].mv_x = mp4_state->mp4_direct_mv[4][0];
                    mb_bwd_mv[0].mv_y = mp4_state->mp4_direct_mv[4][1];
                    mb_bwd_mv[1].mv_x = mp4_state->mp4_direct_mv[5][0];
                    mb_bwd_mv[1].mv_y = mp4_state->mp4_direct_mv[5][1];
                    mb_bwd_mv[2].mv_x = mp4_state->mp4_direct_mv[6][0];
                    mb_bwd_mv[2].mv_y = mp4_state->mp4_direct_mv[6][1];
                    mb_bwd_mv[3].mv_x = mp4_state->mp4_direct_mv[7][0];
                    mb_bwd_mv[3].mv_y = mp4_state->mp4_direct_mv[7][1];

                    mb_bwd_mv_c[0].mv_x = mb_bwd_mv_c[1].mv_x = mb_bwd_mv_c[2].mv_x = mb_bwd_mv_c[3].mv_x = ref->bwd_mv_c[0][0];
                    mb_bwd_mv_c[0].mv_y = mb_bwd_mv_c[1].mv_y = mb_bwd_mv_c[2].mv_y = mb_bwd_mv_c[3].mv_y = ref->bwd_mv_c[0][1];
                }
                break;
            case MB_TYPE_01: // interpolate mc+q
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 1;

                // set first forward MV
                mb_fwd_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].x;
                mb_fwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y;
                mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1];
                // set first backward MB
                mb_bwd_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].x;
                mb_bwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y;
                mb_bwd_mv_c[0].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1];

                if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.field_prediction == 1)) {
                    // 16x8 field mc
                    mb_type.mb_field_mc_flag = 1;

                    mb_fwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y >> 1;
                    mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1] >> 1;
                    mb_bwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y >> 1;
                    mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1] >> 1;

                    // pred_size
                    pred_size.pred_size_blk0 = 1;
                    pred_size.pred_size_blk2 = 1;
                    // second forward MV
                    mb_fwd_mv[2].mv_x = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].x;
                    mb_fwd_mv[2].mv_y = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y >> 1;
                    mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[1][0];
                    mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[1][1] >> 1;
                    // forward field reference
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk0 = mp4_state->hdr.forward_top_field_reference;
                    fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk2 = mp4_state->hdr.forward_bottom_field_reference;

                    // second backward MV
                    mb_bwd_mv[2].mv_x = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].x;
                    mb_bwd_mv[2].mv_y = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y >> 1;
                    mb_bwd_mv_c[2].mv_x = ref->bwd_mv_c[1][0];
                    mb_bwd_mv_c[2].mv_y = ref->bwd_mv_c[1][1] >> 1;
                    // backward field reference
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk0 = mp4_state->hdr.backward_top_field_reference;
                    bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk2 = mp4_state->hdr.backward_bottom_field_reference;
                } else {
                    // 16x16 block size
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                }

                break;
            case MB_TYPE_001: // backward mc+q
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 0;
                mp4_state->hdr.mb_bwd_mc = 1;

                pred_mode.pred_mode_blk0 = 2;
                pred_mode.pred_mode_blk1 = 2;
                pred_mode.pred_mode_blk2 = 2;
                pred_mode.pred_mode_blk3 = 2;
                // set first backward MB
                mb_bwd_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].x;
                mb_bwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y;
                mb_bwd_mv_c[0].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1];

                if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.field_prediction == 1)) {
                    mb_type.mb_field_mc_flag = 1;
                    mb_bwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y >> 1;
                    mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1] >> 1;
                    // pred_size
                    pred_size.pred_size_blk0 = 1;
                    pred_size.pred_size_blk2 = 1;
                    // second backward MV
                    mb_bwd_mv[2].mv_x = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].x;
                    mb_bwd_mv[2].mv_y = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][5].y >> 1;
                    mb_bwd_mv_c[2].mv_x = ref->bwd_mv_c[1][0];
                    mb_bwd_mv_c[2].mv_y = ref->bwd_mv_c[1][1] >> 1;
                    // backward field reference
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk0 = mp4_state->hdr.backward_top_field_reference;
                    bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                    bwd_ref_idx.bot_field_blk2 = mp4_state->hdr.backward_bottom_field_reference;
                } else {
                    bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                }
                break;
            case MB_TYPE_0001: // forward mc+q
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 0;

                pred_mode.pred_mode_blk0 = 1;
                pred_mode.pred_mode_blk1 = 1;
                pred_mode.pred_mode_blk2 = 1;
                pred_mode.pred_mode_blk3 = 1;

                // set first forward MV
                mb_fwd_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].x;
                mb_fwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y;
                mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1];

                if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.field_prediction == 1)) {
                    mb_type.mb_field_mc_flag = 1;
                    pred_size.pred_size_blk0 = 1;
                    pred_size.pred_size_blk2 = 1;
                    // field mv should div2 here
                    mb_fwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y >> 1;
                    mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1] >> 1;
                    // second forward MV
                    mb_fwd_mv[2].mv_x = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].x;
                    mb_fwd_mv[2].mv_y = mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][4].y >> 1;
                    mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[1][0];
                    mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[1][1] >> 1;

                    // forward field reference
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk0 = mp4_state->hdr.forward_top_field_reference;
                    fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                    fwd_ref_idx.bot_field_blk2 = mp4_state->hdr.forward_bottom_field_reference;
                } else {
                    fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                }

                break;
            case MB_TYPE_00001: // intra
                mp4_state->hdr.mb_intra = 1;
                mp4_state->hdr.mb_fwd_mc = 0;
                mp4_state->hdr.mb_bwd_mc = 0;

                mb_type.mpeg_intra = 1;
                mb_type.dct_type = mp4_state->hdr.dct_type;
                mb_type.mb_cbp = mp4_state->hdr.cbp;
                break;
            default:
                loge("error mb_type in B-VOP!, mb_type: %d\n", mp4_state->hdr.mb_type);
                /* unknown type: do not keep the previous macroblock's state,
                 * emit a defined forward-predicted MB with no coded blocks */
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 0;
                mb_type.mb_field_mc_flag = 0;
                mb_type.mb_cbp = 0;
                mb_type.dct_type = 0;
                break;
            }
        } else { // direct mode when modb is 1
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 1;

            mb_type.mb_cbp = 0;
            mb_type.dct_type = 0;

            if ((mp4_state->hdr.interlaced) &&
                (mp4_state->fieldpredictedmap[(mb_ypos + 1) * mp4_state->fieldpredictedmap_stride + mb_xpos + 1] == 1)) {
                // 16x8
                mb_type.mb_field_mc_flag = 1;
                pred_size.pred_size_blk0 = 1;
                pred_size.pred_size_blk2 = 1;
                // forward top field reference
                fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                fwd_ref_idx.bot_field_blk0 = mp4_state->fieldrefmap[2 * mb_xpos + mb_ypos * mp4_state->fieldrefmap_stride];
                // forward bottom field reference
                fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                fwd_ref_idx.bot_field_blk2 = mp4_state->fieldrefmap[2 * mb_xpos + mb_ypos * mp4_state->fieldrefmap_stride + 1];
                // backward top field reference
                bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                bwd_ref_idx.bot_field_blk0 = 0;
                // backward bottom field reference
                bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                bwd_ref_idx.bot_field_blk2 = 1;

                // forward top field
                mb_fwd_mv[0].mv_x = mp4_state->mp4_direct_mv[0][0];
                mb_fwd_mv[0].mv_y = mp4_state->mp4_direct_mv[0][1] >> 1;
                mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1] >> 1;
                // forward bottom field
                mb_fwd_mv[2].mv_x = mp4_state->mp4_direct_mv[2][0];
                mb_fwd_mv[2].mv_y = mp4_state->mp4_direct_mv[2][1] >> 1;
                mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[1][0];
                mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[1][1] >> 1;
                // backward top field
                mb_bwd_mv[0].mv_x = mp4_state->mp4_direct_mv[1][0];
                mb_bwd_mv[0].mv_y = mp4_state->mp4_direct_mv[1][1] >> 1;
                mb_bwd_mv_c[0].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1] >> 1;
                // backward bottom field
                mb_bwd_mv[2].mv_x = mp4_state->mp4_direct_mv[3][0];
                mb_bwd_mv[2].mv_y = mp4_state->mp4_direct_mv[3][1] >> 1;
                mb_bwd_mv_c[2].mv_x = ref->bwd_mv_c[1][0];
                mb_bwd_mv_c[2].mv_y = ref->bwd_mv_c[1][1] >> 1;
            } else {
                pred_size.pred_size_blk0 = 3;
                pred_size.pred_size_blk1 = 3;
                pred_size.pred_size_blk2 = 3;
                pred_size.pred_size_blk3 = 3;

                // forward ref idx
                fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
                fwd_ref_idx.ref_idx_blk1 = ref->fwd_frame_id;
                fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                fwd_ref_idx.ref_idx_blk3 = ref->fwd_frame_id;

                // backward ref idx
                bwd_ref_idx.ref_idx_blk0 = ref->bwd_frame_id;
                bwd_ref_idx.ref_idx_blk1 = ref->bwd_frame_id;
                bwd_ref_idx.ref_idx_blk2 = ref->bwd_frame_id;
                bwd_ref_idx.ref_idx_blk3 = ref->bwd_frame_id;

                // Y0, Y1, Y2, Y3 blocks' forward motion vectors
                mb_fwd_mv[0].mv_x = mp4_state->mp4_direct_mv[0][0];
                mb_fwd_mv[0].mv_y = mp4_state->mp4_direct_mv[0][1];
                mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1];

                mb_fwd_mv[1].mv_x = mp4_state->mp4_direct_mv[1][0];
                mb_fwd_mv[1].mv_y = mp4_state->mp4_direct_mv[1][1];
                mb_fwd_mv_c[1].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[1].mv_y = ref->fwd_mv_c[0][1];

                mb_fwd_mv[2].mv_x = mp4_state->mp4_direct_mv[2][0];
                mb_fwd_mv[2].mv_y = mp4_state->mp4_direct_mv[2][1];
                mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[0][1];

                mb_fwd_mv[3].mv_x = mp4_state->mp4_direct_mv[3][0];
                mb_fwd_mv[3].mv_y = mp4_state->mp4_direct_mv[3][1];
                mb_fwd_mv_c[3].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[3].mv_y = ref->fwd_mv_c[0][1];

                // Y0, Y1, Y2, Y3 blocks' backward motion vectors
                mb_bwd_mv[0].mv_x = mp4_state->mp4_direct_mv[4][0];
                mb_bwd_mv[0].mv_y = mp4_state->mp4_direct_mv[4][1];
                mb_bwd_mv_c[0].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[0].mv_y = ref->bwd_mv_c[0][1];

                mb_bwd_mv[1].mv_x = mp4_state->mp4_direct_mv[5][0];
                mb_bwd_mv[1].mv_y = mp4_state->mp4_direct_mv[5][1];
                mb_bwd_mv_c[1].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[1].mv_y = ref->bwd_mv_c[0][1];

                mb_bwd_mv[2].mv_x = mp4_state->mp4_direct_mv[6][0];
                mb_bwd_mv[2].mv_y = mp4_state->mp4_direct_mv[6][1];
                mb_bwd_mv_c[2].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[2].mv_y = ref->bwd_mv_c[0][1];

                mb_bwd_mv[3].mv_x = mp4_state->mp4_direct_mv[7][0];
                mb_bwd_mv[3].mv_y = mp4_state->mp4_direct_mv[7][1];
                mb_bwd_mv_c[3].mv_x = ref->bwd_mv_c[0][0];
                mb_bwd_mv_c[3].mv_y = ref->bwd_mv_c[0][1];
            }
        }
    } else {    // not_coded MB in B-VOP
        mp4_state->hdr.mb_intra = 0;
        mp4_state->hdr.mb_fwd_mc = 1;
        mp4_state->hdr.mb_bwd_mc = 0;

        mb_type.mb_field_mc_flag = 0;
        mb_type.mb_cbp = 0;
        mb_type.dct_type = 0;

        pred_mode.pred_mode_blk0 = 1;
        pred_mode.pred_mode_blk1 = 1;
        pred_mode.pred_mode_blk2 = 1;
        pred_mode.pred_mode_blk3 = 1;

        fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;

        // MVs should be zero for not_coded MB
        mb_fwd_mv[0].mv_x = 0;
        mb_fwd_mv[0].mv_y = 0;
#ifdef MPEG4_DUMP_ENABLE
        fprintf(_mp4_state->ctx->fp_mb_info, "  not_coded MB, fwd-pred, mv(0, 0)\n");
#endif
    }

    len = write_mb_cfg_header(len, &mb_type, mp4_state);

    if (mp4_state->hdr.mb_intra) {
        /* intra MB: no MV registers to write */
    } else if (mp4_state->hdr.mb_fwd_mc && !mp4_state->hdr.mb_bwd_mc) {
        len = write_fwd_mv_regs(_mp4_state->ctx, len, &fwd_ref_idx, &pred_size, &pred_mode,
                    mb_fwd_mv, mb_fwd_mv_c);
    } else {
        len = write_bidir_mv_regs(_mp4_state->ctx, len, &fwd_ref_idx, &bwd_ref_idx,
                      &pred_size, &pred_mode,
                      mb_fwd_mv, mb_bwd_mv,
                      mb_fwd_mv_c, mb_bwd_mv_c);
    }

    ref->mb_cfg_info_list[mp4_state->hdr.mba].len = len;
}

static void mp4_set_svop_mbinfo(struct mp4_state *_mp4_state)
{
    reference_t *ref = &_mp4_state->ctx->ref;
    struct mp4_state *mp4_state = _mp4_state;
    int mb_xpos = mp4_state->hdr.mba % mp4_state->mb_width;
    int mb_ypos = mp4_state->hdr.mba / mp4_state->mb_width;
    reg_mpeg_mb_type mb_type = {0};
    reg_quant_param q_scale = {0};
    reg_ref_idx fwd_ref_idx = {0};
    reg_mb_mv mb_fwd_mv[4] = {{0}, {0}, {0}, {0}};
    reg_mb_mv mb_fwd_mv_c[4] = {{0}, {0}, {0}, {0}};
    reg_pred_size pred_size = {0};
    reg_pred_mode pred_mode = {0};
    int len = 1;
    uint32_t *pVal;

    pred_mode.pred_mode_blk0 = 1;
    pred_mode.pred_mode_blk1 = 1;
    pred_mode.pred_mode_blk2 = 1;
    pred_mode.pred_mode_blk3 = 1;

    mb_type.mb_cbp = mp4_state->hdr.cbp;
    if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.cbp != 0))
        mb_type.dct_type = mp4_state->hdr.dct_type;
    else
        mb_type.dct_type = 0;

    if (!mp4_state->hdr.not_coded) {
        if ((mp4_state->hdr.derived_mb_type == INTRA) || (mp4_state->hdr.derived_mb_type == INTRA_Q)) { // 3, 4
            mp4_state->hdr.mb_intra = 1;
            mp4_state->hdr.mb_fwd_mc = 0;
            mp4_state->hdr.mb_bwd_mc = 0;

            change_cbp_intra(mp4_state);

            mb_type.mpeg_intra = 1;
            mb_type.dct_type = mp4_state->hdr.dct_type;
            mb_type.mb_cbp = mp4_state->hdr.cbp;
            mb_type.mb_field_mc_flag = 0;

#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  %s, intra\n", mb_type_name[mp4_state->hdr.derived_mb_type]);
#endif
        } else if ((mp4_state->hdr.derived_mb_type == INTER) || (mp4_state->hdr.derived_mb_type == INTER_Q)) { // 0, 1
            if (mp4_state->hdr.mcsel == 1) {
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 0;
                loge("GMC, fwd_ifdx: %d", ref->fwd_frame_id);

                mb_type.mpeg_gmc = 1;
                // GMC MVs
                mb_fwd_mv[0].mv_x = mp4_state->gmc_lum_mv_x;
                mb_fwd_mv[0].mv_y = mp4_state->gmc_lum_mv_y;
                mb_fwd_mv_c[0].mv_x = mp4_state->gmc_chrom_mv_x;
                mb_fwd_mv_c[0].mv_y = mp4_state->gmc_chrom_mv_y;
                fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
            } else {
                mp4_state->hdr.mb_intra = 0;
                mp4_state->hdr.mb_fwd_mc = 1;
                mp4_state->hdr.mb_bwd_mc = 0;

                // set MVs and prediction type
                // set first forward MV
                mb_fwd_mv[0].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].x;
                mb_fwd_mv[0].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].y;
                mb_fwd_mv_c[0].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[0].mv_y = ref->fwd_mv_c[0][1];
                fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;

                if ((mp4_state->hdr.interlaced == 1) && (mp4_state->hdr.field_prediction == 1)) {
                    // field prediction
                    mb_type.mb_field_mc_flag = 1;
                    // pred_size
                    pred_size.pred_size_blk0 = 1;
                    pred_size.pred_size_blk2 = 1;

                    mb_fwd_mv[2].mv_x =
                        (unsigned long)((mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].x) & 0x1fff);
                    mb_fwd_mv[2].mv_y =
                        (unsigned long)((mp4_state->mv_field[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][0].y) & 0x1fff);
                    mb_fwd_mv_c[2].mv_x = ref->fwd_mv_c[0][0];
                    mb_fwd_mv_c[2].mv_y = ref->fwd_mv_c[0][1];
                    // forward field reference
                    fwd_ref_idx.bot_field_blk0 = mp4_state->hdr.forward_top_field_reference;
                    fwd_ref_idx.bot_field_blk2 = mp4_state->hdr.forward_bottom_field_reference;
                    fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
                }
            }
        } else if (mp4_state->hdr.derived_mb_type == INTER4V) { // 2
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 0;

            // pred_size
            pred_size.pred_size_blk0 = 3;
            pred_size.pred_size_blk1 = 3;
            pred_size.pred_size_blk2 = 3;
            pred_size.pred_size_blk3 = 3;

            // ref_idx
            fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
            fwd_ref_idx.ref_idx_blk1 = ref->fwd_frame_id;
            fwd_ref_idx.ref_idx_blk2 = ref->fwd_frame_id;
            fwd_ref_idx.ref_idx_blk3 = ref->fwd_frame_id;

            // set 4 MVs
            for (int i = 0; i < 4; i++) {
                mb_fwd_mv[i].mv_x = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].x;
                mb_fwd_mv[i].mv_y = mp4_state->mv[(mb_ypos + 1) * mp4_state->MV_stride + mb_xpos + 1][i].y;
                mb_fwd_mv_c[i].mv_x = ref->fwd_mv_c[0][0];
                mb_fwd_mv_c[i].mv_y = ref->fwd_mv_c[0][1];
            }
        } else if (mp4_state->hdr.derived_mb_type == 5) { // H.263 inter4v+q
            /* not parsed by the H.263 path yet: set a defined state instead of
             * reusing the previous macroblock's */
            loge("mpeg4: unsupported mb_type 5 in S-VOP");
            mp4_state->hdr.mb_intra = 0;
            mp4_state->hdr.mb_fwd_mc = 1;
            mp4_state->hdr.mb_bwd_mc = 0;
            mb_type.mb_field_mc_flag = 0;
            mb_type.mb_cbp = 0;
        }
    } else {
        // not_coded MB in S-VOP
        logi("not_coded MB in S-VOP, use GMC");
        mp4_state->hdr.mb_intra = 0;
        mp4_state->hdr.mb_fwd_mc = 1;
        mp4_state->hdr.mb_bwd_mc = 0;

        mb_type.mpeg_gmc = 1;
        mb_type.mpeg_skip = 0;
        mb_type.mb_cbp = 0;
        mb_type.dct_type = 0;
        // GMC MVs
        mb_fwd_mv[0].mv_x = mp4_state->gmc_lum_mv_x;
        mb_fwd_mv[0].mv_y = mp4_state->gmc_lum_mv_y;
        mb_fwd_mv_c[0].mv_x = mp4_state->gmc_chrom_mv_x;
        mb_fwd_mv_c[0].mv_y = mp4_state->gmc_chrom_mv_y;
        fwd_ref_idx.ref_idx_blk0 = ref->fwd_frame_id;
    }

    // MPEG_MB_TYPE_REG
    pVal = (uint32_t *)&mb_type;
    ref->cur_mb_cfg_ptr[len++] = *pVal;

    // MB_QSCALE
    q_scale.quant_scale_code = mp4_state->hdr.quantizer;
    q_scale.q_scale_type = mp4_state->hdr.quant_type;

    pVal = (uint32_t *)&q_scale;
    ref->cur_mb_cfg_ptr[len++] = *pVal;

    if (mp4_state->hdr.mb_fwd_mc) {
        // MB_FWD_IDX
        pVal = (uint32_t *)&fwd_ref_idx;
        ref->cur_mb_cfg_ptr[len++] = *pVal;
        // PRED_SIZE
        pVal = (uint32_t *)&pred_size;
        ref->cur_mb_cfg_ptr[len++] = *pVal;
        // PRED_MODE
        pVal = (uint32_t *)&pred_mode;
        ref->cur_mb_cfg_ptr[len++] = *pVal;
#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  MB_FWD_IDX: %08x\n", *((uint32_t *)&fwd_ref_idx));
            fprintf(_mp4_state->ctx->fp_mb_info, "  PRED_SIZE: %08x\n", *((uint32_t *)&pred_size));
            fprintf(_mp4_state->ctx->fp_mb_info, "  PRED_MODE: %08x\n", *((uint32_t *)&pred_mode));
#endif
        // MB_REF_IDX
        for (int i = 0; i < 5; i++) {
            ref->cur_mb_cfg_ptr[len++] = i;
#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  FRAME_IDX: %08x\n", i);
#endif
        }
        // Y_MV
        for (int i = 0; i < 4; i++) {
            pVal = (uint32_t *)&mb_fwd_mv[i];
            ref->cur_mb_cfg_ptr[len++] = *pVal;
        }
        // C_MV
        for (int i = 0; i < 4; i++) {
            pVal = (uint32_t *)&mb_fwd_mv_c[i];
            ref->cur_mb_cfg_ptr[len++] = *pVal;
        }
#ifdef MPEG4_DUMP_ENABLE
            fprintf(_mp4_state->ctx->fp_mb_info, "  FWD MV0: %08x\n", *((uint32_t *)&mb_fwd_mv[0]));
            fprintf(_mp4_state->ctx->fp_mb_info, "  FWD MV0: %08x\n", *((uint32_t *)&mb_fwd_mv[0]));
#endif
    }

    ref->mb_cfg_info_list[mp4_state->hdr.mba].len = len;
}

// set packet information when resync_mark is found
// set GOB information when resync_mark is found
// save software recon result ( for_ref, back_ref, recontruct ) to files
