/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg12 register interface
 *
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include "mpeg_register.h"
#include "ve_top_register.h"
#include "mpeg4_decoder.h"
#include "avc_register_v2.h"
#include "mpp_log.h"
#include "ve.h"
#include "mpp_mem.h"


/* Bytes of the config table this picture used.  The table is packed (each
 * macroblock appends at cur_mb_cfg_ptr, which only moves forward), so the sum of
 * the per macroblock lengths is exactly the written prefix. */
static int mb_cfg_used_len(struct mpeg4_ctx *s)
{
    int data_len = 0;
    int total_mbs = s->ref.mp4_state->mb_width * s->ref.mp4_state->mb_height;

    for (int i = 0; i < total_mbs; i++) {
        data_len += s->ref.mb_cfg_info_list[i].len * 4;
        if (s->ref.mb_cfg_info_list[i].len == 0) {
            loge("mb_addr: %d, mb_cfg_data is 0", i);
        }
    }

    return data_len;
}

/* Push the used prefix out to memory for the engine.  `phy`/`data` is what the
 * engine reads (the parser's table, or the copy on the overlapped path), and
 * `data_len` is also the byte_len config_mb_info_data() hands over. */
static void save_mb_info_data(struct mpeg4_ctx *s, struct ve_buffer *phy,
                              uint32_t *data, int data_len)
{
    if (data_len > 0)
        ve_buffer_sync_range(phy, (unsigned char *)data, data_len, CACHE_CLEAN);

#ifdef MPEG4_DUMP_ENABLE
    char fPath[1024];

    fprintf(s->fp_reg, "// write mb info\n");
    fprintf(s->fp_reg, "write_mem %08x %08x load_data_%d.txt\n", phy->phy_addr, data_len, s->dec_frame_num);

    // careful, we should 256 byte align for gsim
    int align_size = (data_len + 255) / 256 * 256;
    fprintf(s->fp_reg, "// pat_dram_load(0x%02x, 0x%x, 0x%x);\n", s->dec_frame_num, phy->phy_addr, align_size);

    snprintf(fPath, sizeof(fPath), "%s/dram_load%02x.bin", s->asic_path, s->dec_frame_num);
    FILE *fp_bin = fopen(fPath, "wb");
    if (fp_bin == NULL) {
        loge("Couldn't open nalu save file \n");
        return;
    }
    fwrite(data, 1, data_len, fp_bin);

    if (align_size != data_len) {
        logd("===================> data_len: %d, align_size: %d", data_len, align_size);
        unsigned char a[256] = {0};
        fwrite(a, 1, align_size - data_len, fp_bin);
    }
    fclose(fp_bin);
#endif
}

// same with mpeg1/2
static int config_vpu_reg(struct mpeg4_ctx *s)
{
    int retry = 1000;

    write_reg(s->regs_base + VE_CLK_REG, 1, s->fp_reg);
    write_reg(s->regs_base + VE_RST_REG, 0, s->fp_reg);

    while ((read_reg(s->regs_base + VE_RST_REG) >> 16) != 0) {
        if (--retry <= 0) {
            loge("VE reset timeout");
            return -1;
        }
        usleep(1);
    }

    write_reg(s->regs_base + VE_INIT_REG, 1, s->fp_reg);
    write_reg(s->regs_base + VE_IRQ_REG, 1, s->fp_reg);
    write_reg(s->regs_base + VE_AVC_EN_REG, 1, s->fp_reg);
    return 0;
}

// same with mpeg1/2
static void config_glb_reg(struct mpeg4_ctx *s, enum CODEC_TYPE type)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config codec type\n");

    write_reg(s->regs_base + GLB_CODEC_TYPE_REG, type, s->fp_reg);

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config irq\n");

    write_reg(s->regs_base + GLB_INT_REG, 0x07, s->fp_reg);
    write_reg(s->regs_base + GLB_STATUS_REG, 0x37, s->fp_reg);
}

// same with mpeg1/2
static void config_pic_init(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config pic init\n");

    write_reg(s->regs_base + GLB_CTRL_REG, 1, s->fp_reg);
}

static void config_picture_size(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config picture size\n");

#ifndef AIC_1602
    struct reg_glb_pic_size pic_size = {0};

    pic_size.pic_x_size = s->ref.mp4_state->mb_width * 16;
    pic_size.pic_y_size = s->ref.mp4_state->mb_height * 16;

    uint32_t *pVal = (uint32_t *)&pic_size;
    write_reg(s->regs_base + GLB_PIC_SIZE_REG, *pVal, s->fp_reg);

    struct reg_glb_mb_size mb_size = {0};
    mb_size.pic_mb_x = s->ref.mp4_state->mb_width - 1;
    mb_size.pic_mb_y = s->ref.mp4_state->mb_height - 1;
    pVal = (uint32_t *)&mb_size;
    write_reg(s->regs_base + GLB_PIC_MB_SIZE_REG, *pVal, s->fp_reg);
#endif
}

static void config_mb_info_data(struct mpeg4_ctx *s, struct ve_buffer *phy, int data_len)
{
#ifndef AIC_1602
    reg_mpeg_mb_info_cfg cfg = {0};
    uint32_t *pVal = (uint32_t *)&cfg;

    cfg.byte_len = data_len;
    cfg.requst = 1;

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config mb_info\n");

    write_reg(s->regs_base + MPEG_MB_CFG_BASE_ADDR_REG, phy->phy_addr, s->fp_reg);
    write_reg(s->regs_base + MPEG_MB_CFG_REG, *pVal, s->fp_reg);
#endif
}

// diffrent with mpeg1/2
static void config_header_info(struct mpeg4_ctx *s)
{
    uint32_t *pVal;

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config picture type\n");

#ifndef AIC_1602
    struct reg_avc_slice_type slice_type = {0};
    // slice_type.bottom_field_flag = mpeg12->pic_code_extension.picture_structure == BOTTOM_FIELD;
    slice_type.field_pic_flag = 0; // s->ref.mp4_state->hdr.interlaced;
    pVal = (uint32_t *)&slice_type;
    write_reg(s->regs_base + AVC_SLICE_TYPE_REG, *pVal, s->fp_reg);

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config first mb_addr\n");

    struct reg_fst_mb_addr fst_mb_addr = {0};
    fst_mb_addr.first_mb_x = 0;
    fst_mb_addr.first_mb_y = 0;
    fst_mb_addr.first_slice_in_pic = 1;
    pVal = (uint32_t *)&fst_mb_addr;
    write_reg(s->regs_base + AVC_FST_MB_ADDR_REG, *pVal, s->fp_reg);
#endif
}

// only in mpeg4
static void config_mc_register(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config mc register\n");

    // 1/4 precison
    struct mc_ctrl val = {0};
    val.round = s->ref.mp4_state->hdr.rounding_type;
    val.quart_interp = s->ref.mp4_state->hdr.quarter_pixel;
    uint32_t *pVal = (uint32_t *)&val;
    write_reg(s->regs_base + MC_CTRL_REG, *pVal, s->fp_reg);
}

static void config_dblk_register(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config dblk pic type register\n");

    int pic_xsize = s->ref.mp4_state->mb_width * 16;
    int pic_ysize = s->ref.mp4_state->mb_height * 16;
    uint32_t *pVal;

    struct reg_pic_type pic_type = {0};
    memset(&pic_type, 0, sizeof(int));
    pic_type.mbaff = 0;
    pic_type.bottom_field_flag = 0;
    pic_type.field = 0; // s->ref.mp4_state->hdr.interlaced;  // TODO: maybe error
    pVal = (uint32_t *)&pic_type;
    write_reg(s->regs_base + DBLK_PIC_TYPE_REG, *pVal, s->fp_reg);

    struct reg_pic_size pic_size = {0};
    pic_size.pic_xsize = pic_xsize;
    pic_size.pic_ysize = pic_ysize;
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config dblk pic size register\n");
    pVal = (uint32_t *)&pic_size;
    write_reg(s->regs_base + DBLK_PIC_SIZE_REG, *pVal, s->fp_reg);

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config dblk en register\n");
    write_reg(s->regs_base + DBLK_EN_REG, 0, s->fp_reg);

    struct reg_dec_config dec_config = {0};
    dec_config.dec_chroma_idc = 0; //! s->pic_code_extension.chroma_420_type;
    dec_config.dec_luma_only = 0;  //! s->pic_code_extension.chroma_420_type;
    dec_config.dec_range_en = 0;
    dec_config.dec_wr_en = 1;

    dec_config.endian = 0;

    dec_config.uv_interleave = 0;
    dec_config.uv_alternative = 0;
    pVal = (uint32_t *)&dec_config;

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config dblk dec register\n");
    write_reg(s->regs_base + DEC_CONFIG_REG, *pVal, s->fp_reg);
    write_reg(s->regs_base + DEC_FRAME_IDX_REG, s->ref.cur_frame_id, s->fp_reg);
}

static void config_mpeg_quant_matrix(struct mpeg4_ctx *s)
{
#ifndef AIC_1602
    int i;
    uint32_t *pVal = NULL;
    reg_mpeg_quant_matrix qm_val = {0};

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config intra quant matrix\n");
    qm_val.mpeg_quant_matrix_access = 1;
    qm_val.mpeg_quant_matrix_write = 1;
    for (i = 0; i < 64; i++) {
        qm_val.quant_matrix_addr = i;
        qm_val.quant_matrix_data = s->ref.mp4_state->hdr.intra_quant_matrix[i];
        pVal = (uint32_t *)&qm_val;
        write_reg(s->regs_base + MPEG_QUANT_MATRIX_REG, *pVal, s->fp_reg);
    }

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config inter quant matrix\n");
    for (i = 0; i < 64; i++) {
        qm_val.quant_matrix_addr = 64 + i;
        qm_val.quant_matrix_data = s->ref.mp4_state->hdr.nonintra_quant_matrix[i];
        pVal = (uint32_t *)&qm_val;
        write_reg(s->regs_base + MPEG_QUANT_MATRIX_REG, *pVal, s->fp_reg);
    }
    if (s->fp_reg)
        fprintf(s->fp_reg, "// quant matrix release\n");
    write_reg(s->regs_base + MPEG_QUANT_MATRIX_REG, 0, s->fp_reg);
#endif
}

// different with mpeg1/2
static void config_picture_info_register(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config picture info register\n");

    uint32_t *pVal;
    unsigned int xsize = 0, ysize = 0, stride = 0;
    frame_reg_offset0 offset0;
    memset(&offset0, 0, sizeof(int));
    frame_reg_offset1 offset1;
    memset(&offset1, 0, sizeof(int));
    if ((s->ref.mp4_state->userdata_codec_version < 500) && (s->ref.mp4_state->userdata_codec_version != 0) &&
        (s->ref.mp4_state->userdata_codec_version != 263)) {
        xsize = s->ref.mp4_state->horizontal_size;
        ysize = s->ref.mp4_state->vertical_size;
    } else {
        // divx5, h263
        xsize = s->ref.mp4_state->mb_width * 16;
        ysize = s->ref.mp4_state->mb_height * 16;
    }

    offset0.cbcr_interleaved = 0;
    offset0.frame_map = 0;
    offset0.color_mode = 0; // YUV420
    stride = s->ref.mp4_state->mb_width * 16; // stride

    for (int i = 0; i < MPEG4_FRAME_NUM; i++) {
        if (s->ref.frame[i]) {
            /* every slot past the reference pool is a rotation output */
            if (s->decoder.rotmir_flag && s->fm_ref &&
                i >= s->ref_frame_num) {
                offset1.pic_xsize = s->ref.rotmir_h_stride;
                offset1.pic_ysize = s->ref.rotmir_v_stride;
                offset0.stride = s->ref.rotmir_h_stride;
            } else {
                offset1.pic_xsize = xsize;
                offset1.pic_ysize = ysize;
                offset0.stride = stride;
            }
            pVal = (uint32_t *)&offset0;
            write_reg(s->regs_base + PIC_INFO_START_REG + (5 * i) * 4, *pVal, s->fp_reg);
            pVal = (uint32_t *)&offset1;
            write_reg(s->regs_base + PIC_INFO_START_REG + (5 * i + 1) * 4, *pVal, s->fp_reg);
            write_reg(s->regs_base + PIC_INFO_START_REG + (5 * i + 2) * 4, s->ref.frame[i]->phy_addr[0], s->fp_reg);
            write_reg(s->regs_base + PIC_INFO_START_REG + (5 * i + 3) * 4, s->ref.frame[i]->phy_addr[1], s->fp_reg);
            write_reg(s->regs_base + PIC_INFO_START_REG + (5 * i + 4) * 4, s->ref.frame[i]->phy_addr[2], s->fp_reg);
        }
    }

    write_reg(s->regs_base + PIC_INFO_WRITE_END_REG, 0, s->fp_reg);
}

static void config_frame_buffer(struct mpeg4_ctx *s)
{
#ifndef AIC_1602
    uint32_t *pVal;

    if (s->fp_reg)
        fprintf(s->fp_reg, "// config cur frame idx\n");

    write_reg(s->regs_base + GLB_CUR_FRM_IDX_REG, s->ref.cur_frame_id, s->fp_reg);

    if (s->ref.mp4_state->hdr.prediction_type != I_VOP) {
        if (s->fp_reg)
            fprintf(s->fp_reg, "// config ref frame idx\n");

        reg_mpeg_ref_frm_idx ref_idx = {0};
        ref_idx.fwd_frm_idx = s->ref.fwd_frame_id;
        ref_idx.bwd_frm_idx = s->ref.bwd_frame_id;
        pVal = (uint32_t *)&ref_idx;
        write_reg(s->regs_base + MPEG_REF_BUF_IDX_REG, *pVal, s->fp_reg);
    }
#endif
}

static void config_pp_register(struct mpeg4_ctx *s)
{
    int rotate = MPP_ROTATION_GET(s->decoder.rotmir_flag);
    int flip_v = MPP_FLIP_V_GET(s->decoder.rotmir_flag);
    int flip_h = MPP_FLIP_H_GET(s->decoder.rotmir_flag);
    struct reg_pp_ctrl pp_ctrl = {0};
    uint32_t *pVal;

    if (s->fp_reg) {
        fprintf(s->fp_reg, "// config pp frame idx\n");
    }

    if (rotate != MPP_ROTATION_0 || flip_h || flip_v) {
        pp_ctrl.rotmir_en = 1;
        if (rotate == MPP_ROTATION_0) {
            pp_ctrl.rotate = 0;
        } else if (rotate == MPP_ROTATION_90) { // right rotate 90 (clockwise)
            pp_ctrl.rotate = 3;
        } else if (rotate == MPP_ROTATION_180) {
            pp_ctrl.rotate = 2;
        } else if (rotate == MPP_ROTATION_270) { // left rotate 90 (counter-clockwise)
            pp_ctrl.rotate = 1;
        }
    }

    pp_ctrl.mirror = (flip_v ? 1 : 0) | (flip_h ? 2 : 0);

    pVal = (uint32_t *)&pp_ctrl;
    write_reg(s->regs_base + PP_CTRL_REG, *pVal, s->fp_reg);

    if (s->decoder.rotmir_flag && s->ref.cur_rotmir_id >= 0) {
        write_reg(s->regs_base + PP_FRAME_IDX_REG, s->ref.cur_rotmir_id, s->fp_reg);
    } else {
        write_reg(s->regs_base + PP_FRAME_IDX_REG, s->ref.cur_frame_id, s->fp_reg);
    }
}

static void config_slice_start(struct mpeg4_ctx *s)
{
    if (s->fp_reg)
        fprintf(s->fp_reg, "// config slice start\n");

    write_reg(s->regs_base + GLB_CTRL_REG, 2, s->fp_reg);
}

#ifdef MPEG4_COMP_RES
int compare_output_data(struct mpeg4_ctx *s, unsigned char *data, int size, int frm_num, int idx)
{
    unsigned char *comp_buf = NULL;
    char file_name[384] = {0};
    FILE *fp = NULL;

    comp_buf = (unsigned char*)mpp_alloc(size);
    if (comp_buf == NULL) {
        loge("malloc buf failed");
        return -1;
    }

    snprintf(file_name, sizeof(file_name), "/mnt/sdcard/mpeg4_cmp/ve_%s/comp%d%d.bin", s->pattern_name, frm_num, idx);
    fp = fopen(file_name, "rb");
    if (fp == NULL) {
        loge("open file:%s failed!\n", file_name);
        mpp_free(comp_buf);
        return -1;
    }
    fread(comp_buf, 1, size, fp);

    for (int i = 0; i < size; i++) {
        if (data[i] != comp_buf[i]) {
            loge("data err, pos: %d, hw:%x sw:%x", i, data[i], comp_buf[i]);
            return -1;
        }
    }
    fclose(fp);
    mpp_free(comp_buf);

    return 0;
}
#endif

void dump_output_data(struct mpeg4_ctx *s)
{
    unsigned char *hw_data[3] = {0};
    struct mpp_buf *video = NULL;
    int data_size[3] = {0};

    video = &s->ref.frame[s->ref.cur_frame_id]->mpp_frame.buf;
    if (NULL == video) {
        loge("video is null, cur_frame_id:%d", s->ref.cur_frame_id);
        return;
    }
    data_size[0] = video->size.height * video->stride[0];
    data_size[1] = data_size[2] = data_size[0] / 4;

    for (int i = 0; i < 3; i++) {
        dmabuf_sync(video->fd[i], CACHE_INVALID);
        hw_data[i] = mmap(NULL, data_size[i], PROT_READ, MAP_SHARED, video->fd[i], 0);
        if (hw_data[i] == MAP_FAILED) {
            loge("dmabuf alloc mmap failed!");
            break;
        }

#ifdef MPEG4_COMP_RES
        compare_output_data(s, hw_data[i], data_size[i], s->dec_frame_num, i);
#endif
#if MPEG4_DUMP_ENABLE
        char path[512] = {0};
        FILE *fp = NULL;
        snprintf(path, sizeof(path), "%s/comp%d%d.bin", s->asic_path, s->dec_frame_num, i);
        fp = fopen(path, "wb");
        if (fp) {
            fwrite(hw_data[i], 1, data_size[i], fp);
            fclose(fp);
        } else {
            loge("fopen file failed!");
        }
#endif
        munmap(hw_data[i], data_size[i]);
    }
}

/* With the client held: reset the block, configure it and kick. */
static int ve_mpeg4_hw_run(struct mpeg4_ctx *s)
{
    mp4_ve_job_t *job = &s->ref.ve_job;

    if (s->first_pic == 0) {
        s->first_pic = 1;
        ve_reset();
    }

    if (config_vpu_reg(s))
        return -1;

    config_glb_reg(s, MPEG4_DEC);
    config_pic_init(s);
    config_picture_size(s);
    config_mb_info_data(s, s->ref.mb_cfg_phy_addr, job->table_len);

    config_header_info(s);
    config_mc_register(s);
    config_dblk_register(s);
    config_mpeg_quant_matrix(s);
    config_picture_info_register(s);
    config_frame_buffer(s);
    config_pp_register(s);

    config_slice_start(s);
    return 0;
}

/* Wait for the interrupt, reset the block on timeout, then release the client. */
static void mp4_wait_release(unsigned int *status)
{
    if (ve_wait(status) < 0) {
        loge("ve wait irq timeout");
        ve_reset();
    }
    ve_put_client();
}

/* Hand one job to the worker; the parser waits only for the kick. */
static int ve_mpeg4_submit_worker(struct mpeg4_ctx *s)
{
    int failed;

    pthread_mutex_lock(&s->ve_worker_lock);
    s->ve_kick_done = 0;
    s->ve_submit_req = 1;
    pthread_cond_signal(&s->ve_worker_cond);
    while (!s->ve_kick_done)
        pthread_cond_wait(&s->ve_worker_cond, &s->ve_worker_lock);
    failed = s->ve_kick_failed;
    pthread_mutex_unlock(&s->ve_worker_lock);

    return failed ? -1 : 0;
}

static void *ve_mpeg4_worker_main(void *arg)
{
    struct mpeg4_ctx *s = (struct mpeg4_ctx *)arg;
    mp4_ve_job_t *job = &s->ref.ve_job;

    for (;;) {
        int failed = 0;
        unsigned int status = 0;

        pthread_mutex_lock(&s->ve_worker_lock);
        while (s->ve_worker_run && !s->ve_submit_req)
            pthread_cond_wait(&s->ve_worker_cond, &s->ve_worker_lock);
        if (!s->ve_worker_run) {
            pthread_mutex_unlock(&s->ve_worker_lock);
            break;
        }
        s->ve_submit_req = 0;
        pthread_mutex_unlock(&s->ve_worker_lock);

        if (ve_get_client() < 0) {
            failed = 1;
        } else if (ve_mpeg4_hw_run(s)) {
            ve_put_client();
            failed = 1;
        }

        /* kicked or failed: the parser may run */
        pthread_mutex_lock(&s->ve_worker_lock);
        job->done = 0;
        s->ve_kick_failed = failed;
        s->ve_kick_done = 1;
        pthread_cond_signal(&s->ve_worker_cond);
        pthread_mutex_unlock(&s->ve_worker_lock);

        if (failed)
            continue;

        mp4_wait_release(&status);

        pthread_mutex_lock(&s->ve_worker_lock);
        job->status = status;
        job->done = 1;
        pthread_cond_signal(&s->ve_worker_cond);
        pthread_mutex_unlock(&s->ve_worker_lock);
    }
    return NULL;
}

int ve_mpeg4_worker_start(struct mpeg4_ctx *s)
{
    if (NULL == s)
        return -1;
    if (s->ve_worker_run)
        return 0;

    pthread_mutex_init(&s->ve_worker_lock, NULL);
    pthread_cond_init(&s->ve_worker_cond, NULL);
    s->ve_submit_req = 0;
    s->ve_kick_done = 0;
    s->ve_kick_failed = 0;
    s->ve_worker_run = 1;

    if (pthread_create(&s->ve_worker, NULL, ve_mpeg4_worker_main, s) != 0) {
        s->ve_worker_run = 0;
        pthread_cond_destroy(&s->ve_worker_cond);
        pthread_mutex_destroy(&s->ve_worker_lock);
        loge("mpeg4: VE worker create failed");
        return -1;
    }
    logi("mpeg4: VE worker on, hardware lock per job");
    return 0;
}

void ve_mpeg4_worker_stop(struct mpeg4_ctx *s)
{
    if (NULL == s || !s->ve_worker_run)
        return;

    pthread_mutex_lock(&s->ve_worker_lock);
    s->ve_worker_run = 0;
    pthread_cond_signal(&s->ve_worker_cond);
    pthread_mutex_unlock(&s->ve_worker_lock);

    pthread_join(s->ve_worker, NULL);
    pthread_cond_destroy(&s->ve_worker_cond);
    pthread_mutex_destroy(&s->ve_worker_lock);
}

/*
 * Submit the picture just parsed.  The parser waits until the worker holds the
 * VE client and has kicked; the IRQ wait happens later.  Returns 0 if kicked.
 */
int ve_mpeg4_submit(struct mpeg4_ctx *s, int deferred)
{
    mp4_ve_job_t *job;
    int data_len, ret;

    if (NULL == s) {
        loge("ve_mpeg4_submit: no decoder");
        return -1;
    }

    /* one job in flight: reap the previous one after this picture's parse */
    ve_mpeg4_finish_pending(s);

    job = &s->ref.ve_job;
    job->submit_failed = 0;

    data_len = mb_cfg_used_len(s);
    if (s->ref.mb_cfg_overflow) {
        loge("mpeg4: mb table %d bytes does not fit the %d byte buffer, picture dropped",
             data_len, s->ref.mb_cfg_capacity);
        goto fail;
    }

    if ((unsigned int)data_len > s->ref.mb_cfg_max_used) {
        s->ref.mb_cfg_max_used = data_len;
        MP4_VE_TRACE("table peak: %d bytes (%d%% of %d), buf %d\n", data_len,
                     data_len * 100 / s->ref.mb_cfg_capacity,
                     s->ref.mb_cfg_capacity, s->ref.mb_cfg_parse_idx);
    }

    job->deferred = deferred ? 1 : 0;
    job->table_len = data_len;

    MP4_VE_TRACE("submit: table %d bytes, buf %d, deferred %d, peak %u\n", data_len,
                 s->ref.mb_cfg_parse_idx, deferred, s->ref.mb_cfg_max_used);

    /* the clean needs no VE client */
    MPEG_TS_SLICE_BEGIN(MPEG_TS_ST(s));
    save_mb_info_data(s, s->ref.mb_cfg_phy_addr, s->ref.mb_cfg_data, data_len);
    MPEG_TS_SAVE_DONE(MPEG_TS_ST(s));

    job->type = MPEG_TS_TYPE_MPEG4_VOP(s->ref.mp4_state->hdr.prediction_type);
    s->ref.mb_cfg_job_idx = s->ref.mb_cfg_parse_idx;

    MPEG_TS_SUBMIT(job->t_submit);
    MPEG_TS_JOB_STASH(MPEG_TS_ST(s), job);

    ret = ve_mpeg4_submit_worker(s);
    job->active = (ret == 0);
    job->submit_failed = (ret != 0);
    return ret;

fail:
    job->submit_failed = 1;
    return -1;
}

/* Close a reaped job: report the engine error and let its frame go. */
static int ve_job_finish(struct mpeg4_ctx *s, unsigned int status)
{
    mp4_ve_job_t *job = &s->ref.ve_job;

    if (status & (1 << 1)) {
        int id = s->decoder.rotmir_flag
                 ? (job->commit ? job->cur_rotmir_id : s->ref.cur_rotmir_id)
                 : (job->commit ? job->cur_frame_id : s->ref.cur_frame_id);

        loge("decode error, status: %x", status);
        /* keep the unwritten frame off screen, the publish path returns it */
        if (id >= 0 && id < MPEG4_FRAME_NUM)
            s->ref.frame_render[id] = 0;
    }

    job->active = 0;

#if defined(MPEG4_DUMP_ENABLE) || defined(MPEG4_COMP_RES)
    dump_output_data(s);
#endif
    return (int)status;
}

static int ve_mpeg4_complete_worker(struct mpeg4_ctx *s)
{
    mp4_ve_job_t *job = &s->ref.ve_job;
    unsigned int status;

    pthread_mutex_lock(&s->ve_worker_lock);
    while (!job->done)
        pthread_cond_wait(&s->ve_worker_cond, &s->ve_worker_lock);
    status = job->status;
    pthread_mutex_unlock(&s->ve_worker_lock);

    return ve_job_finish(s, status);
}

/* Reap the job in flight: the worker has already waited for the IRQ. */
int ve_mpeg4_complete(struct mpeg4_ctx *s)
{
    if (NULL == s || !s->ref.ve_job.active)
        return 0;

    return ve_mpeg4_complete_worker(s);
}

