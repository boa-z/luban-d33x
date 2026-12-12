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
#include <unistd.h>
#include "mpp_ge.h"
#include "vg_drm.h"
#include "ge_mem.h"

#define BUF_W            400
#define BUF_H            400
#define SRC_CROP_X       0
#define SRC_CROP_Y       0
#define SRC_CROP_W       300
#define SRC_CROP_H       300
#define DST_CROP_X       100
#define DST_CROP_Y       100
#define DST_CROP_W       300
#define DST_CROP_H       300
#define SRC_COLOR        0x80FF0000
#define DST_COLOR        0x800000FF
#define CLEAR_COLOR      0x00000000
#define DRM_DEVICE_PATH  "/dev/dri/card0"
#define INVALID_FD       -1

static void ge_fill_rect(struct mpp_ge *ge, struct mpp_buf *buf,
                         int x, int y, int w, int h, unsigned int color)
{
    struct ge_fillrect fill = {0};
    fill.type = GE_NO_GRADIENT;
    fill.start_color = color;
    fill.dst_buf = *buf;
    fill.dst_buf.crop_en = 1;
    fill.dst_buf.crop.x = x;
    fill.dst_buf.crop.y = y;
    fill.dst_buf.crop.width = w;
    fill.dst_buf.crop.height = h;

    mpp_ge_fillrect(ge, &fill);
    mpp_ge_emit(ge);
    mpp_ge_sync(ge);
}

void show_usage(const char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("Options:\n");
    printf("\n  Alpha Blend Control:\n");
    printf("  --alpha-en <0|1>          Enable alpha blending (default: 1)\n");
    printf("  --alpha-rules <0-13>      Porter-Duff blend rules (default: 0=GE_PD_NONE)\n");
    printf("  --src-alpha-mode <0-2>    Source alpha mode (default: 0=pixel)\n");
    printf("  --dst-alpha-mode <0-2>    Destination alpha mode (default: 0=pixel)\n");
    printf("  --src-global-alpha <0-255> Source global alpha (default: 255)\n");
    printf("  --dst-global-alpha <0-255> Destination global alpha (default: 255)\n");

    printf("\n  Color Key Control:\n");
    printf("  --color-key-en <0|1>      Enable color key (default: 0)\n");
    printf("  --color-key-value <hex>   Color key value in 0xRRGGBB format (default: 0x000000)\n");

    printf("\n  Help:\n");
    printf("  --help                    Show this help message\n");
}

int main(int argc, char **argv)
{
    struct mpp_ge *ge = NULL;
    struct ge_buf *src = NULL;
    struct mpp_buf dst = {0};
    drm_dev_t drm_dev = {0};
    struct ge_ctrl ctrl = {0};
    struct ge_bitblt blt = {0};

    int src_allocated = 0;
    int drm_opened = 0;
    int src_fd_added = 0;
    int dma_fd_added = 0;
    int dma_fd = INVALID_FD;

    int alpha_en = 1;
    int alpha_rules = GE_PD_NONE;
    int src_alpha_mode = 0;
    int dst_alpha_mode = 0;
    int src_global_alpha = 255;
    int dst_global_alpha = 255;

    int color_key_en = 0;
    unsigned int color_key_value = 0x000000;

    int opt;
    static struct option long_options[] = {
        {"alpha-en", required_argument, 0, 0},
        {"alpha-rules", required_argument, 0, 0},
        {"src-alpha-mode", required_argument, 0, 0},
        {"dst-alpha-mode", required_argument, 0, 0},
        {"src-global-alpha", required_argument, 0, 0},
        {"dst-global-alpha", required_argument, 0, 0},

        {"color-key-en", required_argument, 0, 0},
        {"color-key-value", required_argument, 0, 0},

        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    while (1) {
        int option_index = 0;
        opt = getopt_long(argc, argv, "h", long_options, &option_index);
        if (opt == -1)
            break;

        switch (opt) {
        case 0:
            if (strncmp(long_options[option_index].name, "alpha-en", strlen("alpha-en")) == 0) {
                alpha_en = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "alpha-rules", strlen("alpha-rules")) == 0) {
                alpha_rules = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "src-alpha-mode", strlen("src-alpha-mode")) == 0) {
                src_alpha_mode = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "dst-alpha-mode", strlen("dst-alpha-mode")) == 0) {
                dst_alpha_mode = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "src-global-alpha", strlen("src-global-alpha")) == 0) {
                src_global_alpha = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "dst-global-alpha", strlen("dst-global-alpha")) == 0) {
                dst_global_alpha = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "color-key-en", strlen("color-key-en")) == 0) {
                color_key_en = atoi(optarg);
            } else if (strncmp(long_options[option_index].name, "color-key-value", strlen("color-key-value")) == 0) {
                color_key_value = strtoul(optarg, NULL, 0);
            }
            break;
        case 'h':
        default:
            show_usage(argv[0]);
            return 0;
        }
    }

    if (alpha_en < 0 || alpha_en > 1 ||
        alpha_rules < GE_PD_NONE || alpha_rules > GE_PD_DST ||
        src_alpha_mode < 0 || src_alpha_mode > 2 ||
        dst_alpha_mode < 0 || dst_alpha_mode > 2 ||
        src_global_alpha < 0 || src_global_alpha > 255 ||
        dst_global_alpha < 0 || dst_global_alpha > 255 ||
        color_key_en < 0 || color_key_en > 1) {
        printf("Invalid parameter\n");
        show_usage(argv[0]);
        return 0;
    }

    printf("=== ArtVG GE Blend Test Configuration ===\n");
    printf("Alpha Blend: en=%d, rules=%d, src_mode=%d, dst_mode=%d\n",
           alpha_en, alpha_rules, src_alpha_mode, dst_alpha_mode);
    printf("Global Alpha: src=%d, dst=%d\n", src_global_alpha, dst_global_alpha);
    printf("Color Key: en=%d, value=0x%08x\n", color_key_en, color_key_value);
    printf("============================================\n\n");

    ge = mpp_ge_open();
    if (!ge) {
        printf("Failed to open ge adapter\n");
        goto cleanup;
    }
    if (ge_dmabuf_open() != 0) {
        printf("Failed to open dma heap\n");
        goto cleanup;
    }

    src = ge_buf_malloc(BUF_W, BUF_H, MPP_FMT_ARGB_8888);
    if (!src) {
        printf("Failed to allocate source buffer\n");
        goto cleanup;
    }
    src_allocated = 1;

    if (mpp_ge_add_dmabuf(ge, src->buf.fd[0]) != 0) {
        printf("Failed to add DMA FD for src\n");
        goto cleanup;
    }
    src_fd_added = 1;

    ge_fill_rect(ge, &src->buf, 0, 0, BUF_W, BUF_H, CLEAR_COLOR);
    ge_fill_rect(ge, &src->buf, SRC_CROP_X, SRC_CROP_Y, SRC_CROP_W, SRC_CROP_H, SRC_COLOR);

    if (drm_device_open(&drm_dev, DRM_DEVICE_PATH, -1) != 0) {
        printf("Failed to open DRM device\n");
        goto cleanup;
    }
    drm_opened = 1;

    memset(&dst, 0, sizeof(dst));
    dst.fd[0] = INVALID_FD;
    dst.fd[1] = INVALID_FD;
    dst.fd[2] = INVALID_FD;

    if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &dst) != 0) {
        printf("Failed to convert DRM buffer to MPP buffer\n");
        goto cleanup;
    }

    if (mpp_ge_add_dmabuf(ge, dst.fd[0]) != 0) {
        printf("Failed to add DMA FD for dst\n");
        goto cleanup;
    }
    dma_fd_added = 1;
    dma_fd = dst.fd[0];

    ge_fill_rect(ge, &dst, 0, 0, BUF_W, BUF_H, CLEAR_COLOR);
    ge_fill_rect(ge, &dst, DST_CROP_X, DST_CROP_Y, DST_CROP_W, DST_CROP_H, DST_COLOR);

    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.alpha_en = alpha_en;
    ctrl.alpha_rules = alpha_rules;
    ctrl.src_alpha_mode = src_alpha_mode;
    ctrl.src_global_alpha = src_global_alpha;
    ctrl.dst_alpha_mode = dst_alpha_mode;
    ctrl.dst_global_alpha = dst_global_alpha;
    ctrl.ck_en = color_key_en;
    ctrl.ck_value = color_key_value;

    memset(&blt, 0, sizeof(blt));
    blt.src_buf = src->buf;
    blt.src_buf.crop_en = 1;
    blt.src_buf.crop.x = 0;
    blt.src_buf.crop.y = 0;
    blt.src_buf.crop.width = BUF_W;
    blt.src_buf.crop.height = BUF_H;

    blt.dst_buf = dst;
    blt.dst_buf.crop_en = 1;
    blt.dst_buf.crop.x = 0;
    blt.dst_buf.crop.y = 0;
    blt.dst_buf.crop.width = BUF_W;
    blt.dst_buf.crop.height = BUF_H;

    blt.ctrl = ctrl;

    if (mpp_ge_bitblt(ge, &blt) != 0) {
        printf("Failed to execute bitblt operation\n");
        goto cleanup;
    }

    if (mpp_ge_emit(ge) != 0) {
        printf("Failed to emit buffer\n");
        goto cleanup;
    }

    if (mpp_ge_sync(ge) != 0) {
        printf("Failed to finish buffer\n");
        goto cleanup;
    }

    if (drm_buffer_flush(&drm_dev, 0) != 0) {
        printf("Failed to flush buffer\n");
    }

    if (drm_wait_vsync(&drm_dev) != 0) {
        printf("Failed to wait for vsync\n");
        goto cleanup;
    }

    printf("Test completed successfully. Press Enter to exit...\n");

    getchar();

cleanup:
    if (dma_fd_added && dma_fd != INVALID_FD && ge != NULL) {
        mpp_ge_rm_dmabuf(ge, dma_fd);
    }

    if (src_fd_added && ge != NULL) {
        mpp_ge_rm_dmabuf(ge, src->buf.fd[0]);
    }

    if (src_allocated) {
        ge_buf_free(src);
    }

    ge_dmabuf_close();

    if (drm_opened) {
        drm_device_close(&drm_dev);
    }

    if (ge != NULL) {
        mpp_ge_close(ge);
    }

    return 0;
}
