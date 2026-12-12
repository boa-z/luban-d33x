/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 decoder interface
 *
 */

#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "mpeg4_decoder.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "ve.h"

// unsigned char *mpeg_yuv_buf;

#ifdef MPEG4_DUMP_ENABLE
static const char g_mpeg4_name[] = "mpeg4";
#endif

void mpeg4_init_debug(struct mpeg4_ctx *s, const char *out_dir)
{
#ifdef MPEG4_DUMP_ENABLE
    char file_dir_path[256] = {0};

    /* one directory per instance and per process: two decoders used to write
     * the same dump files */
    snprintf(s->pattern_name, sizeof(s->pattern_name), "%s_%d_%p",
             g_mpeg4_name, (int)getpid(), (void *)s);

    // get the directory path
    snprintf(file_dir_path, sizeof(file_dir_path), "%s/ve_%s", out_dir, s->pattern_name);
    mkdir(file_dir_path, 0755);
    snprintf(s->dump_dir, sizeof(s->dump_dir), "%s", file_dir_path);

    char file_name[640] = {0};
    snprintf(s->ip_path, sizeof(s->ip_path), "%s/ip", file_dir_path);
    mkdir(s->ip_path, 0755);

    snprintf(s->asic_path, sizeof(s->asic_path), "%s/asic", file_dir_path);
    mkdir(s->asic_path, 0755);

    char tmp_log_dir[512];
    snprintf(tmp_log_dir, sizeof(tmp_log_dir), "%s/tmp_log", s->ip_path);
    mkdir(tmp_log_dir, 0755);

    snprintf(file_name, sizeof(file_name), "%s/mb_coeff.txt", tmp_log_dir);
    s->fp_mb_coeff = fopen(file_name, "wb");
    if (s->fp_mb_coeff == NULL)
        loge("open s->fp_mb_coeff failed, %s", file_name);

    snprintf(file_name, sizeof(file_name), "%s/mb_cfg_data.txt", tmp_log_dir);
    s->fp_mb_cfg_data = fopen(file_name, "wb");

    snprintf(file_name, sizeof(file_name), "%s/tmp_log/mb_info.txt", s->ip_path);
    s->fp_mb_info = fopen(file_name, "wb");
    if (s->fp_mb_info == NULL) {
        loge("Can't open idct out file!");
        return;
    }

    char path[512] = {0};
    snprintf(path, sizeof(path), "%s/aic_cmd.txt", s->ip_path);
    s->fp_reg = fopen(path, "wb");
    if (s->fp_reg == NULL) {
        loge("aic_cmd.txt open fialed");
    }
#endif
    return;
}

int mpeg4_deinit_debug(struct mpeg4_ctx *s)
{
#ifdef MPEG4_DUMP_ENABLE
    if (s->fp_mb_cfg_data)
        fclose(s->fp_mb_cfg_data);

    if (s->fp_mb_coeff)
        fclose(s->fp_mb_coeff);

    if (s->fp_reg) {
        fclose(s->fp_reg);
    }
#endif
    return 0;
}

static void reset_data_cache(struct mpeg4_data_cache *cache)
{
    if (cache->data != NULL) {
        mpp_free(cache->data);
        cache->data = NULL;
    }
    cache->len = 0;
}

static int mpeg4_find_start_code(struct mpeg4_ctx *s, unsigned char *data, int len, int *offset, int *frm_len)
{
    int i = 0;
    unsigned int start_code;
    int find_start_code = 0;
    int nstart = 0;

    *frm_len = 0;

    for (i = 0; i < (len - 4); i++) {
        start_code = (data[i] << 24) | (data[i + 1] << 16) | (data[i + 2] << 8) | data[i + 3];
        if (VOP_START_CODE == start_code) {
            find_start_code = 1;
            break;
        }
    }

    if (find_start_code != 1) {
        logw("mpeg4: can not find start code");
        return -1;
    }

    /* offset and frm_len share this start; leading zero padding is skipped
     * by the start-code scan itself */
    nstart = i;
    if (0 == s->non_first_packet) {
        s->non_first_packet = 1;
        nstart = 0;
    }
    *offset = nstart;

    find_start_code = 0;
    for (i += 4; i < (len - 4); i++) {
        start_code = (data[i] << 24) | (data[i + 1] << 16) | (data[i + 2] << 8) | data[i + 3];
        if (VOP_START_CODE == start_code) {
            find_start_code = 1;
            break;
        }
    }

    if (find_start_code == 1) {
        if (data[i - 1] == 0) {
            *frm_len = i - nstart - 1;
        } else {
            *frm_len = i - nstart;
        }
    } else {
        *frm_len = len - nstart;
    }

    return 0;
}

void mpeg_save_mb_coeff(struct mp4_state *mp4_state, short *block, int block_num)
{
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 8; j++) {
#ifdef MPEG4_DUMP_ENABLE
            fprintf(mp4_state->ctx->fp_mb_coeff, "%5d ", block[8 * i + j]);
#endif
            mp4_state->mpeg_coef_matrix[block_num][8 * i + j] = block[8 * i + j];
        }
#ifdef MPEG4_DUMP_ENABLE
        fprintf(mp4_state->ctx->fp_mb_coeff, "\n");
#endif
    }
}

int __mpeg4_decode_init(struct mpp_decoder *ctx, struct decode_config *config)
{
    struct mpeg4_ctx *s = NULL;
    int ret;

    if ((NULL == ctx) || (NULL == config)) {
        loge("invalid parameter[%p, %p]", ctx, config);
        return -1;
    }

    s = (struct mpeg4_ctx *)ctx;

    /*
     * No output bitmap and no stride: the hardware decodes into frame manager
     * buffers.  dec_frame.bmp was a fixed 2048x2048x1.5 (6 MiB) software buffer
     * whose only consumers (get_notcoded_mp4picture(), decore_show_type()) were
     * dead paths, so the fields and their whole parameter chain are gone.
     */
    ret = decore_init_handler(s);
    if (ret != 0) {
        loge("mpeg4 init failed\n");
        return -1;
    }

    s->ve_buf_handle = ve_buffer_allocator_create(VE_BUFFER_TYPE_DMA);
    if (NULL == s->ve_buf_handle) {
        decore_release_handler(s);
        loge("ve_buffer_allocator_create failed");
        return -1;
    }

    s->extra_frame_num = config->extra_frame_num;

    struct packet_manager_init_cfg cfg;
    cfg.buffer_size = config->bitstream_buffer_size;
    cfg.ve_buf_handle = s->ve_buf_handle;
    cfg.packet_count = config->packet_count;
    s->decoder.pm = pm_create(&cfg);
    if (NULL == s->decoder.pm) {
        loge("pm_create failed");
        ve_buffer_allocator_destroy(s->ve_buf_handle);
        s->ve_buf_handle = NULL;
        decore_release_handler(s);
        return -1;
    }

    /* the worker owns the VE client from kick to interrupt */
    if (ve_mpeg4_worker_start(s) != 0) {
        pm_destroy(s->decoder.pm);
        s->decoder.pm = NULL;
        ve_buffer_allocator_destroy(s->ve_buf_handle);
        s->ve_buf_handle = NULL;
        decore_release_handler(s);
        return -1;
    }

    return 0;
}

/* Drop the parsed-VOP resume state and the packet data kept for it. */
static void mpeg4_drop_resume_state(struct mpeg4_ctx *s)
{
    mpp_free(s->resume_buf);
    s->resume_buf = NULL;
    s->resume_len = 0;
    s->resume_offset = 0;
    s->ref.pending_submit = 0;
    s->ref.pending_deferred = 0;
}

int __mpeg4_decode_destroy(struct mpp_decoder *ctx)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)ctx;

    if (NULL == s) {
        loge("invalid parameter");
        return -1;
    }

    /* book the last job before the timing summary is printed */
    ve_mpeg4_finish_pending(s);

    mpeg4_drop_resume_state(s);

    ve_mpeg4_worker_stop(s);

    MPEG_TS_SUMMARY("mpeg4", &s->tstat);

    if (0 != decore_release_handler(s)) {
        loge("mpeg4 release failed!");
    }

    if (s->decoder.pm) {
        pm_destroy(s->decoder.pm);
        s->decoder.pm = NULL;
    }

    if (s->ve_buf_handle) {
        ve_buffer_allocator_destroy(s->ve_buf_handle);
        s->ve_buf_handle = NULL;
    }

    ve_close_device();

    reset_data_cache(&s->data_cache);

    mpeg4_deinit_debug(s);

    mpp_free(s);

    return 0;
}

int __mpeg4_decode_frame(struct mpp_decoder *ctx)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)ctx;
    /* offset stays untouched when mpeg4_find_start_code() fails; the trace
     * below prints it either way */
    int ret = 0, len, frm_len, offset = 0;
    unsigned char *data = NULL;
    unsigned char *combined_data = NULL;
    int need_free_combined = 0;
    int resume_done = 0;

    if (NULL == s) {
        loge("invalid parameter");
        return -1;
    }

    // 1. get a packet data
    s->curr_packet = pm_dequeue_ready_packet(s->decoder.pm);
    if (s->curr_packet == NULL) {
        logd("pm_dequeue_ready_packet error, ready_packet num: %d", pm_get_ready_packet_num(s->decoder.pm));
        /*
         * Nothing left to overlap with: reap the job.  Also the only place the
         * last picture reaches the renderer - no next picture triggers its
         * deferred commit, and without it the stream never ends.
         */
        ve_mpeg4_finish_pending(s);
        return DEC_NO_READY_PACKET;
    }
    // s->error = 0; // TODO：set error code
    s->eos = s->curr_packet->flag & PACKET_FLAG_EOS;

    if (s->ref.pending_submit) {
        /* finish the VOP the last call parsed, then continue this packet */
        ret = decore_resume_picture(&s->ref);
        if (ret == DECORE_ACT_NO_EMPTY_FRAME) {
            pm_reclaim_ready_packet(s->decoder.pm, s->curr_packet);
            return DEC_NO_EMPTY_FRAME;
        }
        if (ret != DECORE_ACT_OK) {
            loge("mpeg4: pending picture dropped");
            mpeg4_drop_resume_state(s);
            pm_enqueue_empty_packet(s->decoder.pm, s->curr_packet);
            return ret < 0 ? ret : -1;
        }
        s->dec_frame_num++;

        if (s->resume_buf) {
            data = s->resume_buf;
            len = s->resume_len;
        } else {
            data = s->curr_packet->data;
            len = s->curr_packet->size;
        }

        if (s->resume_offset >= len) {
            resume_done = 1;
        } else {
            data += s->resume_offset;
            len -= s->resume_offset;
        }
    } else {
        data = s->curr_packet->data;
        len = s->curr_packet->size;

        if (s->data_cache.data != NULL && s->data_cache.len > 0) {
            combined_data = mpp_alloc(s->data_cache.len + len);
            if (NULL == combined_data) {
                loge("Failed to allocate memory for combined data!");
                pm_requeue_ready_packet(s->decoder.pm, s->curr_packet);
                return -1;
            } else {
                memcpy(combined_data, s->data_cache.data, s->data_cache.len);
                memcpy(combined_data + s->data_cache.len, data, len);
                data = combined_data;
                len = s->data_cache.len + len;
                reset_data_cache(&s->data_cache);
                need_free_combined = 1;
            }
        }
    }

#ifdef MPEG4_DUMP_ENABLE
    char es_name[640];
    snprintf(es_name, sizeof(es_name), "%s/es.bin", s->dump_dir);
    s->fp_es = fopen(es_name, "wb");
    if (s->fp_es == NULL) {
        loge("es.bin open fialed");
    } else {
        int wt_len = fwrite(data, 1, len, s->fp_es);
        if (wt_len != len) {
            loge("write es error, len: %d, wt_len: %d", len, wt_len);
        }
    }
    fclose(s->fp_es);
#endif

    // init_read_bits(&s->gb, data, len * 8, 0);

    if (resume_done)
        goto out;

    do {
        ret = mpeg4_find_start_code(s, data, len, &offset, &frm_len);
        /* repeats while the scan loops: stopping here is not a stall in scan */
        MP4_VE_TRACE("scan: len %d offset %d frm_len %d ret %d\n",
                     len, offset, frm_len, ret);
        if (ret < 0) {
            reset_data_cache(&s->data_cache);
            s->data_cache.data = mpp_alloc(len);
            if (!s->data_cache.data) {
                loge("process start code error");
                break;
            }
            memcpy(s->data_cache.data, data, len);
            s->data_cache.len = len;
            ret = 0;
            break;
        }
        data += offset;
        len -= offset;

        s->dec_frame.bitstream = data;
        s->dec_frame.length = frm_len;

        ret = decore_frame_handler(s, &s->dec_frame);
        if (ret == DECORE_ACT_NO_EMPTY_FRAME) {
            if (s->ref.pending_submit) {
                unsigned char *base;
                int vop_off;

                if (need_free_combined)
                    base = combined_data;
                else if (s->resume_buf)
                    base = s->resume_buf;
                else
                    base = s->curr_packet->data;

                vop_off = (int)(data - base);
                s->resume_offset = vop_off + frm_len;

                if (need_free_combined) {
                    s->resume_buf = combined_data;
                    s->resume_len = vop_off + len;
                    need_free_combined = 0;
                }
            }

            /* this exit skips the free at the end of the function */
            if (need_free_combined && combined_data != NULL)
                mpp_free(combined_data);
            pm_reclaim_ready_packet(s->decoder.pm, s->curr_packet);
            return DEC_NO_EMPTY_FRAME;
        }
        if (ret < 0) {
            loge("decode frame error");
            break;
        }
        s->dec_frame_num++;
        data += frm_len;
        len -= frm_len;
    } while (len > 3);

out:
    pm_enqueue_empty_packet(s->decoder.pm, s->curr_packet);

    if (need_free_combined && combined_data != NULL)
        mpp_free(combined_data);

    mpeg4_drop_resume_state(s);

    logd("__mpeg_decode_frame >>> out");

    return ret;
}

int __mpeg4_decode_control(struct mpp_decoder *ctx, int cmd, void *param)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)ctx;

    if (NULL == s) {
        loge("invalid parameter");
        return -1;
    }

    return 0;
}

int __mpeg4_decode_reset(struct mpp_decoder *ctx)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)ctx;

    if (NULL == s) {
        loge("invalid parameter");
        return -1;
    }

    /* the frames are about to be reclaimed, the job must not outlive them */
    ve_mpeg4_finish_pending(s);

    fm_decoder_reclaim_all_used_frame(s->decoder.fm);

    fm_reset(s->decoder.fm);
    if (s->fm_ref) {
        fm_decoder_reclaim_all_used_frame(s->fm_ref);
        fm_reset(s->fm_ref);
    }
    pm_reset(s->decoder.pm);
    reset_data_cache(&s->data_cache);
    mpeg4_drop_resume_state(s);

    return 0;
}

static struct dec_ops mpeg4_decoder = {
    .name = "mpeg4",
    .init = __mpeg4_decode_init,
    .destory = __mpeg4_decode_destroy,
    .decode = __mpeg4_decode_frame,
    .control = __mpeg4_decode_control,
    .reset = __mpeg4_decode_reset,
};

struct mpp_decoder *create_mpeg4_decoder(void)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)mpp_alloc(sizeof(struct mpeg4_ctx));
    if (s == NULL) {
        loge("malloc mpeg4_ctx failed");
        return NULL;
    }

    memset(s, 0, sizeof(struct mpeg4_ctx));
    s->data_cache.data = NULL;
    s->data_cache.len = 0;

    s->decoder.ops = &mpeg4_decoder;

    if (ve_open_device() < 0) {
        mpp_free(s);
        return NULL;
    }
    s->regs_base = ve_get_reg_base();
    logd("ve_reg_base: %lx", s->regs_base);

    mpeg4_init_debug(s, "/mnt/sdcard");

    return &s->decoder;
}

/*
 * MPEG4 311 is not supported for now.  Keep the entry point so the public
 * codec type and existing callers stay unchanged; it just returns NULL.
 */
struct mpp_decoder *create_mpeg4_311_decoder(void)
{
    return NULL;
}

