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
#include <errno.h>
#include <getopt.h>
#include <sys/mman.h>
#include <unistd.h>
#include "artvg.h"
#include "vg_drm.h"
#include "dma_allocator.h"
#include "image_array.h"

#define IMG_W 240
#define IMG_H 120

static int dma_buf_mmap(struct mpp_buf *buf, void *map[])
{
    int i;

    for (i = 0; i < 3; i++) {
        if (buf->fd[i] < 0) {
            map[i] = NULL;
            continue;
        }

        size_t map_size = buf->stride[i] * buf->size.height;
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
            size_t map_size = buf->stride[i] * buf->size.height;
            munmap(map[i], map_size);
            map[i] = NULL;
        }
    }
}

extern const image_dsc_t alpha_baby_card_240x120;
extern const image_dsc_t alpha_poney_240x120;

static const char *filter_mode_name(int mode)
{
    static const char *names[] = {
        "OFF", "MEDIAN", "DILATE", "ERODE", "MEAN", "GAUSSIAN",
        "SOBEL_X", "SOBEL_Y", "SCHARR_X", "SCHARR_Y", "LAPLACIAN",
        "SHARPEN", "CUSTOM"
    };
    return (mode >= 0 && mode <= 12) ? names[mode] : "UNKNOWN";
}

static int parse_coeffs(const char *str, int v[9])
{
    const char *p = str;
    int i;

    for (i = 0; i < 9; i++) {
        char *end;
        long val;

        errno = 0;
        val = strtol(p, &end, 10);
        if (end == p || errno == ERANGE)
            return -1;
        v[i] = (int)val;
        p = end;
        if (i < 8) {
            if (*p != ',')
                return -1;
            p++;
        }
    }
    return *p == '\0' ? 0 : -1;
}

static int build_ctrl(artvg_ctrl_t *ctrl, int filter_mode,
                      const char *coeff_str, int shift_bit,
                      int abs_enable, int border_type)
{
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->alpha_en = 1;
    ctrl->src_alpha_mode = ARTVG_ALPHA_PIXEL;
    ctrl->dst_alpha_mode = ARTVG_ALPHA_PIXEL;
    ctrl->src_global_alpha = 255;
    ctrl->dst_global_alpha = 255;
    ctrl->alpha_rules = ARTVG_BLEND_SRC_OVER;

    if (filter_mode > 0) {
        ctrl->filter.mode = filter_mode;
        ctrl->filter.shift_bit = shift_bit;
        ctrl->filter.abs_enable = abs_enable;
        ctrl->filter.border_type = border_type;
        if (filter_mode == ARTVG_FILTER_MODE_CUSTOM && coeff_str[0] != '\0') {
            int v[9];
            if (parse_coeffs(coeff_str, v) != 0) {
                printf("Invalid coeff format: %s (expect 9 ints: a,b,c,d,e,f,g,h,i)\n", coeff_str);
                return -1;
            }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    ctrl->filter.coeff[i][j] = (int8_t)v[i * 3 + j];
        }
    }

    return 0;
}

static int render_and_show(struct artvg *vg, struct mpp_buf *src, struct mpp_buf *dst,
                           drm_dev_t *drm_dev, artvg_ctrl_t *ctrl,
                           artvg_blit_ctl_t *blit_ctl)
{
    artvg_error_t ret;

    ret = artvg_blit(vg, src, dst, NULL, ctrl, blit_ctl);
    if (ret != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: blit failed (%d)\n", ret);
        return -1;
    }

    artvg_dump_cmd(vg);

    if (artvg_flush(vg) != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: flush\n");
        return -1;
    }
    if (artvg_wait_finish(vg) != ARTVG_SUCCESS) {
        printf("[TEST-RESULT] FAIL: wait_finish\n");
        return -1;
    }

    if (drm_dev->fd > 0) {
        if (drm_buffer_flush(drm_dev, 0) != 0) {
            printf("[TEST-RESULT] WARN: drm_buffer_flush\n");
            return -1;
        }
        if (drm_wait_vsync(drm_dev) != 0) {
            printf("[TEST-RESULT] WARN: drm_wait_vsync\n");
            return -1;
        }
        usleep(1000 * 1000);
    }
    return 0;
}

void show_usage(char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("Options:\n");
    printf("  --filter-mode <1-12>   Image filter mode (0=off, 12=CUSTOM, requires --coeff)\n");
    printf("  --coeff <9 ints>       CUSTOM filter kernel, e.g. \"1,2,1,2,4,2,1,2,1\"\n");
    printf("  --shift <0-31>         Filter shift_bit (default 0)\n");
    printf("  --abs <0|1>            Filter abs_enable (default 0)\n");
    printf("  --border <0-2>         Filter border_type (default 0)\n");
    printf("  --all                  Test all filter modes (1-12)\n");
    printf("  --help                 Show this help message\n");
}

int main(int argc, char **argv)
{
    struct artvg *vg = NULL;
    void *src_mmap[3] = {NULL};
    struct mpp_buf *src = NULL;
    struct mpp_buf out = {0};
    drm_dev_t drm_dev = {0};
    artvg_ctrl_t ctrl = {0};
    artvg_blit_ctl_t blit_ctl = {0};

    int filter_mode = 0;
    int all = 0;
    int shift_bit = 0;
    int abs_enable = 0;
    int border_type = 0;
    char coeff_str[128] = "";

    static struct option long_options[] = {
        {"filter-mode", required_argument, 0, 'f'},
        {"coeff", required_argument, 0, 'c'},
        {"shift", required_argument, 0, 's'},
        {"abs", required_argument, 0, 'A'},
        {"border", required_argument, 0, 'B'},
        {"all", no_argument, 0, 'a'},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    int option_index = 0;
    while ((opt = getopt_long(argc, argv, "h", long_options, &option_index)) != -1) {
        switch (opt) {
        case 'f':
            filter_mode = atoi(optarg);
            break;
        case 'c':
            strncpy(coeff_str, optarg, sizeof(coeff_str) - 1);
            break;
        case 's':
            shift_bit = atoi(optarg);
            break;
        case 'A':
            abs_enable = atoi(optarg);
            break;
        case 'B':
            border_type = atoi(optarg);
            break;
        case 'a':
            all = 1;
            break;
        case 'h':
        default:
            show_usage(argv[0]);
            return 0;
        }
    }

    if (filter_mode < 0 || filter_mode > 12) {
        printf("Invalid filter-mode: %d (0-12)\n", filter_mode);
        return -1;
    }
    if (filter_mode == ARTVG_FILTER_MODE_CUSTOM && coeff_str[0] == '\0') {
        printf("CUSTOM filter requires --coeff\n");
        return -1;
    }

    printf("ARTVG Filter DRM Test\n");
    printf("=====================\n");
    printf("Filter: %d (%s)\n", filter_mode, filter_mode_name(filter_mode));

    vg = artvg_create();
    if (!vg) {
        printf("Failed to open artvg\n");
        return -1;
    }

    src = artvg_allocate(vg, IMG_W, IMG_H, MPP_FMT_ARGB_8888);
    if (!src) {
        printf("Failed to allocate source buffer\n");
        goto cleanup;
    }

    if (dma_buf_mmap(src, src_mmap) != 0) {
        printf("Failed to map buffer memory\n");
        goto cleanup;
    }

    if (image_array_read(&alpha_baby_card_240x120, src_mmap[0],
                         src->size.height * src->stride[0]) != 0) {
        printf("Failed to load source image, size = %d\n", alpha_baby_card_240x120.data_size);
        goto cleanup;
    }
    dmabuf_sync(src->fd[0], CACHE_FLUSH);

    if (drm_device_open(&drm_dev, "/dev/dri/card0", -1) != 0) {
        printf("Failed to open DRM device\n");
        goto cleanup;
    }

    if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &out) != 0) {
        printf("Failed to convert DRM buffer to MPP buffer\n");
        goto cleanup;
    }

    if (artvg_add_dma_buf(vg, &out) != ARTVG_SUCCESS) {
        printf("Failed to add DMA FD\n");
        goto cleanup;
    }

    void *drm_map = drm_framebuffer_get_map(&drm_dev, 0);
    if (drm_map && image_array_read_with_stride(&alpha_poney_240x120, drm_map, out.stride[0]) != 0) {
        printf("Failed to load background image\n");
    }

    out.crop_en = 1;
    out.crop.width = IMG_W;
    out.crop.height = IMG_H;

    if (all) {
        for (int m = 1; m <= 12; m++) {
            printf("\n--- Filter mode: %d (%s) ---\n", m, filter_mode_name(m));
            if (build_ctrl(&ctrl, m, coeff_str, shift_bit, abs_enable, border_type) != 0) {
                goto cleanup;
            }
            if (render_and_show(vg, src, &out, &drm_dev, &ctrl, &blit_ctl) != 0) {
                goto cleanup;
            }
        }
    } else {
        if (build_ctrl(&ctrl, filter_mode, coeff_str, shift_bit, abs_enable, border_type) != 0) {
            goto cleanup;
        }
        if (render_and_show(vg, src, &out, &drm_dev, &ctrl, &blit_ctl) != 0) {
            goto cleanup;
        }
    }

    if (artvg_remove_dma_buf(vg, &out) != ARTVG_SUCCESS) {
        printf("Failed to remove DMA FD\n");
        goto cleanup;
    }

    printf("Test completed successfully. Press Enter to exit...\n");
    getchar();

cleanup:
    if (src) {
        dma_buf_unmap(src, src_mmap);
        artvg_free(vg, src);
    }
    drm_device_close(&drm_dev);
    if (vg)
        artvg_destroy(vg);

    return 0;
}
