/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <sys/mman.h>
#include <unistd.h>
#include "artvg.h"
#include "vg_drm.h"
#include "dma_allocator.h"

#define IMG_W 240
#define IMG_H 120
#define THRESHOLD_TOLERANCE_PERCENT 2

static int dma_buf_mmap(struct mpp_buf *buf, void *map[])
{
    int i;

    for (i = 0; i < 3; i++) {
        if (buf->fd[i] < 0) {
            map[i] = NULL;
            continue;
        }

        uint32_t plane_h = buf->size.height;
        if (i > 0 && (buf->format == MPP_FMT_YUV420P || buf->format == MPP_FMT_YUV422P))
            plane_h = (plane_h + 1) / 2;
        size_t map_size = buf->stride[i] * plane_h;
        void *map_mem = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, buf->fd[i], 0);

        if (map_mem == MAP_FAILED) {
            printf("mmap error for fd[%d]\n", i);
            map[i] = NULL;
            return (i == 0) ? -1 : 0;
        }

        memset(map_mem, 0x0, map_size);
        if (dmabuf_sync(buf->fd[i], CACHE_FLUSH) != 0) {
            VG_LOG_WARN("Failed to sync DMA buffer for plane %d", i);
        }
        map[i] = map_mem;
    }

    return 0;
}

static void dma_buf_unmap(struct mpp_buf *buf, void *map[])
{
    int i;

    if (!buf || !map)
        return;

    for (i = 0; i < 3; i++) {
        if (map[i] && buf->fd[i] >= 0) {
            uint32_t plane_h = buf->size.height;
            if (i > 0 && (buf->format == MPP_FMT_YUV420P || buf->format == MPP_FMT_YUV422P))
                plane_h = (plane_h + 1) / 2;
            size_t map_size = buf->stride[i] * plane_h;
            munmap(map[i], map_size);
            map[i] = NULL;
        }
    }
}

static void fill_yuv_gradient(struct mpp_buf *buf, void *map[])
{
    uint8_t *y = map[0];
    int h = buf->size.height;
    int w = buf->size.width;

    for (int row = 0; row < h; row++) {
        memset(y + row * buf->stride[0], row * 255 / (h - 1), w);
    }
    if (map[1]) {
        uint32_t uv_size = buf->stride[1] * (h / 2);
        memset(map[1], 128, uv_size);
        memset(map[2], 128, uv_size);
    }
    dmabuf_sync(buf->fd[0], CACHE_FLUSH);
}

static int verify_threshold_output(struct mpp_buf *out, int threshold_value,
                                   int threshold_mode)
{
    void *map[3] = {NULL};
    int w = out->size.width;
    int h = out->size.height;
    int stride = out->stride[0];
    long total = 0, bright = 0, dark = 0, other = 0;
    int first_other[8] = {0};
    int n_other = 0;

    for (int i = 0; i < 3; i++) {
        if (out->fd[i] < 0) {
            map[i] = NULL;
            continue;
        }
        uint32_t plane_h = out->size.height;
        if (i > 0 && (out->format == MPP_FMT_YUV420P || out->format == MPP_FMT_YUV422P))
            plane_h = (plane_h + 1) / 2;
        size_t map_size = out->stride[i] * plane_h;
        map[i] = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, out->fd[i], 0);
        if (map[i] == MAP_FAILED) {
            printf("[TEST-RESULT] FAIL: mmap output buffer\n");
            return -1;
        }
    }
    dmabuf_sync(out->fd[0], CACHE_INVALID);

    for (int row = 0; row < h; row++) {
        uint8_t *p = (uint8_t *)map[0] + row * stride;
        for (int col = 0; col < w; col++) {
            total++;
            if (p[col] == 0) {
                dark++;
            } else if (p[col] == 255) {
                bright++;
            } else {
                other++;
                if (n_other < 8)
                    first_other[n_other++] = p[col];
            }
        }
    }
    dmabuf_sync(out->fd[0], CACHE_FLUSH);
    dma_buf_unmap(out, map);

    long expected_dark = threshold_mode ?
        (256 - threshold_value) * w * h / 256 :
        (long)threshold_value * w * h / 256;
    int dark_deviation = (dark > expected_dark) ?
        (int)((dark - expected_dark) * 100 / total) :
        (int)((expected_dark - dark) * 100 / total);

    printf("[TEST-PIXEL] Y plane: total=%ld dark(0)=%ld bright(255)=%ld other=%ld\n",
           total, dark, bright, other);
    printf("[TEST-PIXEL] threshold=%d expected_dark=%ld (deviation %d%%)\n",
           threshold_value, expected_dark, dark_deviation);
    if (n_other > 0) {
        printf("[TEST-PIXEL] other values: ");
        for (int i = 0; i < n_other; i++)
            printf("%d ", first_other[i]);
        printf("\n");
    }

    if (dark_deviation > THRESHOLD_TOLERANCE_PERCENT ||
        other * 100 / total > THRESHOLD_TOLERANCE_PERCENT) {
        printf("[TEST-RESULT] FAIL: threshold binarization mismatch\n");
        return -1;
    }
    printf("[TEST-RESULT] PASS: threshold binarization OK\n");
    return 0;
}

static int build_ctrl(artvg_ctrl_t *ctrl, int threshold_value, int threshold_mode)
{
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->alpha_en = 1;
    ctrl->src_alpha_mode = ARTVG_ALPHA_PIXEL;
    ctrl->dst_alpha_mode = ARTVG_ALPHA_PIXEL;
    ctrl->src_global_alpha = 255;
    ctrl->dst_global_alpha = 255;
    ctrl->alpha_rules = ARTVG_BLEND_SRC_OVER;
    ctrl->threshold.enable = 1;
    ctrl->threshold.mode = threshold_mode;
    ctrl->threshold.threshold_value = threshold_value;
    ctrl->threshold.max_val = 255;
    return 0;
}

void show_usage(char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("Options:\n");
    printf("  --threshold <0-255>    YUV output threshold value (default 128)\n");
    printf("  --threshold-mode <0|1> Threshold mode (default 0)\n");
    printf("  --help                 Show this help message\n");
}

int main(int argc, char **argv)
{
    struct artvg *vg = NULL;
    void *src_mmap[3] = {NULL};
    struct mpp_buf *src = NULL;
    struct mpp_buf *dst = NULL;
    struct mpp_buf *out_yuv = NULL;
    struct mpp_buf fb = {0};
    drm_dev_t drm_dev = {0};
    artvg_ctrl_t ctrl = {0};
    artvg_blit_ctl_t blit_ctl = {0};

    int threshold_value = 128;
    int threshold_mode = 0;
    int verify_ret = 0;

    static struct option long_options[] = {
        {"threshold", required_argument, 0, 't'},
        {"threshold-mode", required_argument, 0, 'T'},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "h", long_options, NULL)) != -1) {
        switch (opt) {
        case 't':
            threshold_value = atoi(optarg);
            break;
        case 'T':
            threshold_mode = atoi(optarg);
            break;
        case 'h':
        default:
            show_usage(argv[0]);
            return 0;
        }
    }

    if (threshold_value > 255) {
        printf("Invalid threshold: %d (0-255)\n", threshold_value);
        return -1;
    }

    printf("ARTVG Threshold DRM Test\n");
    printf("=========================\n");
    printf("Threshold: mode=%d value=%d max_val=255\n",
           threshold_mode, threshold_value);

    vg = artvg_create();
    if (!vg) {
        printf("Failed to open artvg\n");
        return -1;
    }

    uint32_t chip_version = 0;
    artvg_get_version(vg, &chip_version);
    if (chip_version < 0x101) {
        printf("[TEST-RESULT] SKIP: hardware VG version 0x%03x does not support threshold\n",
               chip_version);
        artvg_destroy(vg);
        return 0;
    }

    src = artvg_allocate(vg, IMG_W, IMG_H, MPP_FMT_YUV420P);
    if (!src) {
        printf("Failed to allocate YUV source buffer\n");
        goto cleanup;
    }
    if (dma_buf_mmap(src, src_mmap) != 0) {
        printf("Failed to map YUV source buffer\n");
        goto cleanup;
    }
    fill_yuv_gradient(src, src_mmap);
    printf("[TEST-PIXEL] src Y: row0=%d row60=%d row119=%d (expected 0/127/255)\n",
           ((uint8_t *)src_mmap[0])[0],
           ((uint8_t *)src_mmap[0])[60 * src->stride[0]],
           ((uint8_t *)src_mmap[0])[119 * src->stride[0]]);

    dst = artvg_allocate(vg, IMG_W, IMG_H, MPP_FMT_ARGB_8888);
    if (!dst) {
        printf("Failed to allocate dst buffer\n");
        goto cleanup;
    }
    if (artvg_clear(vg, dst, 0xFF000000) != ARTVG_SUCCESS) {
        printf("Failed to clear dst buffer\n");
        goto cleanup;
    }

    out_yuv = artvg_allocate(vg, IMG_W, IMG_H, MPP_FMT_YUV420P);
    if (!out_yuv) {
        printf("Failed to allocate output buffer\n");
        goto cleanup;
    }

    if (build_ctrl(&ctrl, threshold_value, threshold_mode) != 0) {
        goto cleanup;
    }

    artvg_error_t ret = artvg_blit2(vg, src, dst, out_yuv, NULL, &ctrl, &blit_ctl);
    if (ret != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: blit2 failed (%d)\n", ret);
        goto cleanup;
    }

    artvg_dump_cmd(vg);

    if (artvg_flush(vg) != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: flush\n");
        goto cleanup;
    }
    if (artvg_wait_finish(vg) != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: wait_finish\n");
        goto cleanup;
    }

    verify_ret = verify_threshold_output(out_yuv, threshold_value, threshold_mode);

    if (drm_device_open(&drm_dev, "/dev/dri/card0", -1) == 0) {
        if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &fb) != 0) {
            printf("Failed to convert DRM buffer to MPP buffer\n");
            goto cleanup;
        }

        if (artvg_add_dma_buf(vg, &fb) != ARTVG_SUCCESS) {
            printf("Failed to add DMA FD\n");
            goto cleanup;
        }

        void *drm_map = drm_framebuffer_get_map(&drm_dev, 0);
        if (drm_map)
            memset(drm_map, 0, fb.size.height * fb.stride[0]);

        fb.crop_en = 1;
        fb.crop.x = 0;
        fb.crop.y = 0;
        fb.crop.width = IMG_W;
        fb.crop.height = IMG_H;

        artvg_ctrl_t ctrl2 = {0};
        artvg_blit_ctl_t blit_ctl2 = {0};
        ret = artvg_blit(vg, out_yuv, &fb, NULL, &ctrl2, &blit_ctl2);
        if (ret != ARTVG_SUCCESS) {
            printf("[TEST-RESULT] FAIL: display blit failed (%d)\n", ret);
            goto cleanup;
        }

        artvg_dump_cmd(vg);

        if (artvg_flush(vg) != ARTVG_SUCCESS) {
            printf("[TEST-RESULT] FAIL: flush\n");
            goto cleanup;
        }
        if (artvg_wait_finish(vg) != ARTVG_SUCCESS) {
            printf("[TEST-RESULT] FAIL: wait_finish\n");
            goto cleanup;
        }

        if (drm_buffer_flush(&drm_dev, 0) != 0) {
            printf("[TEST-RESULT] WARN: drm_buffer_flush\n");
        }
        if (drm_wait_vsync(&drm_dev) != 0) {
            printf("[TEST-RESULT] WARN: drm_wait_vsync\n");
        }
        usleep(1000 * 1000);

        if (artvg_remove_dma_buf(vg, &fb) != ARTVG_SUCCESS) {
            printf("Failed to remove DMA FD\n");
        }
    } else {
        printf("Failed to open DRM device, skip display\n");
    }

    printf("Test completed successfully. Press Enter to exit...\n");
    getchar();

cleanup:
    if (src) {
        dma_buf_unmap(src, src_mmap);
        artvg_free(vg, src);
    }
    if (dst)
        artvg_free(vg, dst);
    if (out_yuv)
        artvg_free(vg, out_yuv);
    drm_device_close(&drm_dev);
    if (vg)
        artvg_destroy(vg);

    return (verify_ret != 0) ? -1 : 0;
}
