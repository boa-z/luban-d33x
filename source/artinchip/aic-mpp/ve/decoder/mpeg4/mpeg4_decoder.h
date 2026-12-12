/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *   author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg decoder context
 *
 */

#ifndef _MPEG4_DECODER_H_
#define _MPEG4_DECODER_H_

#include <pthread.h>

#include "mpp_codec.h"
#include "mpp_dec_type.h"
#include "read_bits.h"
#include "ve_buffer.h"
#include "mp4_decore.h"
#include "mp4_vars.h"
#include "mpeg_time_stat.h"

// #define MPEG4_DUMP_ENABLE 1
// #define MPEG4_COMP_RES  1

struct mpeg4_data_cache {
    int len;
    unsigned char *data;
};

struct mpeg4_ctx {
    struct mpp_decoder decoder;
    unsigned long regs_base;

    struct ve_buffer_allocator *ve_buf_handle;
    struct packet *curr_packet;
    int extra_frame_num;
    int eos;

    int non_first_packet;
    dec_frame_t dec_frame;

    int dec_frame_num;

    // save intra DC coeff
    int intra_dc_coeff;

    int first_pic;

    /* VE worker: owns the client from kick to interrupt, so other VE users
     * never wait for a parse */
    pthread_t ve_worker;
    pthread_mutex_t ve_worker_lock;
    pthread_cond_t ve_worker_cond;
    int ve_worker_run;          // thread alive
    int ve_submit_req;          // parser asks for a kick
    int ve_kick_done;           // worker configured and kicked (or failed)
    int ve_kick_failed;

    reference_t ref;
    /* decode/reference frames while rotating, NULL otherwise */
    struct frame_manager *fm_ref;
    int ref_frame_num;

    FILE *fp_reg;
    char pattern_name[128];
    char dump_dir[256];         // per instance dump root, see mpeg4_init_debug

#if MPEG_DEC_TIME_STAT
    struct mpeg_time_stat tstat;    // software parse vs VE job timing
#endif

    struct mpeg4_data_cache data_cache;
    /* A parsed VOP waiting for a frame keeps its packet: where to resume */
    int resume_offset;
    unsigned char *resume_buf;
    int resume_len;

#ifdef MPEG4_DUMP_ENABLE
    char pattern_dir_path[384];
    char ip_path[384];
    char asic_path[384];
    FILE *fp_es;
    FILE *fp_mb_coeff;
    FILE *fp_mb_cfg_data;
    FILE *fp_mb_info;
#endif
};

void mpeg_save_mb_coeff(struct mp4_state *mp4_state, short *block, int block_num);
void mpeg_emit_mb_coeff(struct mp4_state *mp4_state, short *block, int block_num);

/* macroblock configuration built by the parser, see mp4_decore.c */
void mp4_set_mb_info(struct mp4_state *mp4_state);
void mp4_set_mb_info_early(struct mp4_state *mp4_state);

/* header resync helper, see mp4_decore_util.c */
int try_adjust_time_increment(mp4_stream_t *ld, struct mp4_state *mp4_state);

int ve_mpeg4_worker_start(struct mpeg4_ctx *s);
void ve_mpeg4_worker_stop(struct mpeg4_ctx *s);

#endif
