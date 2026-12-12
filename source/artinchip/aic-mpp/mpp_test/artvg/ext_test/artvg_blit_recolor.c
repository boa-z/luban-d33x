/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "artvg.h"
#include "vg_drm.h"
#include "dma_allocator.h"
#include "image_array.h"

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

void show_usage(char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("ArtVG Blit Recolor Test - Tests recolor and color key functionality\n\n");
    printf("Options:\n");
    printf("  --recolor-en <0|1>         Enable recolor (default: 0)\n");
    printf("  --recolor-value <0xAARRGGBB>  Recolor value (default: 0xFF00FF00 green)\n");
    printf("  --colorkey-en <0|1>        Enable color key (default: 0)\n");
    printf("  --colorkey-value <0xAARRGGBB> Color key value (default: 0xFF000000 black)\n");
    printf("  --rotate <0|1|2|3>         Rotation mode (0: 0°, 1: 90°, 2: 180°, 3: 270°)\n");
    printf("  --mirror <0|1|2>           Mirror mode (0: none, 1: horizontal, 2: vertical)\n");
    printf("  --help                     Show this help message\n");
    printf("\nExamples:\n");
    printf("  Test recolor only:\n");
    printf("    %s --recolor-en 1 --recolor-value 0xFF00FF00\n", program_name);
    printf("  Test color key only:\n");
    printf("    %s --colorkey-en 1 --colorkey-value 0xFF000000\n", program_name);
    printf("  Test both together:\n");
    printf("    %s --recolor-en 1 --colorkey-en 1\n", program_name);
}

int main(int argc, char **argv)
{
    struct artvg *vg = NULL;
    void *src_mmap[3] = {NULL};
    struct mpp_buf *src = NULL;
    struct mpp_buf dst = {0};
    drm_dev_t drm_dev = {0};
    artvg_ctrl_t ctrl = {0};
    artvg_blit_ctl_t blit_ctl = {0};

    int rotate = 0;
    int mirror = 0;
    int recolor_en = 0;
    uint32_t recolor_value = 0xFF00FF00;  /* Default: green */
    int colorkey_en = 0;
    uint32_t colorkey_value = 0xFF000000;  /* Default: black */

    static struct option long_options[] = {
        {"recolor-en", required_argument, 0, 'R'},
        {"recolor-value", required_argument, 0, 'r'},
        {"colorkey-en", required_argument, 0, 'K'},
        {"colorkey-value", required_argument, 0, 'k'},
        {"rotate", required_argument, 0, 'o'},
        {"mirror", required_argument, 0, 'm'},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "h", long_options, NULL)) != -1) {
        switch (opt) {
        case 'R':
            recolor_en = atoi(optarg);
            break;
        case 'r':
            recolor_value = strtoul(optarg, NULL, 0);
            break;
        case 'K':
            colorkey_en = atoi(optarg);
            break;
        case 'k':
            colorkey_value = strtoul(optarg, NULL, 0);
            break;
        case 'o':
            rotate = atoi(optarg);
            break;
        case 'm':
            mirror = atoi(optarg);
            break;
        case 'h':
        default:
            show_usage(argv[0]);
            return 0;
        }
    }

    printf("=== ArtVG Blit Recolor Test ===\n\n");

    vg = artvg_create();
    if (!vg) {
        printf("Failed to open artvg\n");
        return -1;
    }

    src = artvg_allocate(vg, alpha_baby_card_240x120.header.w, alpha_baby_card_240x120.header.h, MPP_FMT_ARGB_8888);
    if (!src) {
        printf("Failed to allocate source buffer\n");
        goto cleanup;
    }

    if (dma_buf_mmap(src, src_mmap) != 0) {
        printf("Failed to map buffer memory\n");
        goto cleanup;
    }

    if (image_array_read(&alpha_baby_card_240x120, src_mmap[0], src->size.height * src->stride[0]) != 0) {
        printf("Failed to load source image, size = %d\n", alpha_baby_card_240x120.data_size);
        goto cleanup;
    }
    dmabuf_sync(src->fd[0], CACHE_FLUSH);

    if (drm_device_open(&drm_dev, "/dev/dri/card0", -1) != 0) {
        printf("Failed to open DRM device\n");
        goto cleanup;
    }

    if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &dst) != 0) {
        printf("Failed to convert DRM buffer to MPP buffer\n");
        goto cleanup;
    }

    if (artvg_add_dma_buf(vg, &dst) != ARTVG_SUCCESS) {
        printf("Failed to add DMA FD\n");
        goto cleanup;
    }

    void *drm_map = drm_framebuffer_get_map(&drm_dev, 0);
    if (drm_map && image_array_read_with_stride(&alpha_poney_240x120, drm_map, dst.stride[0]) != 0) {
        printf("Failed to load background image\n");
    }

    /* Configure control parameters */
    ctrl.alpha_en = 0;
    ctrl.src_recolor_en = recolor_en ? 1 : 0;
    ctrl.src_recolor_value = recolor_value;
    ctrl.color_key_en = colorkey_en ? 1 : 0;
    ctrl.color_key_value = colorkey_value;

    blit_ctl.rotate = rotate;
    blit_ctl.mirror = mirror;

    dst.crop_en = 1;
    if (rotate == ARTVG_ROTATE_90 || rotate == ARTVG_ROTATE_270) {
        dst.crop.width = 120;
        dst.crop.height = 240;
    } else {
        dst.crop.width = 240;
        dst.crop.height = 120;
    }

    /* Print configuration */
    printf("Configuration:\n");
    printf("  Rotation: %d (0:0°, 1:90°, 2:180°, 3:270°)\n", rotate);
    printf("  Mirror: %d (0:none, 1:horizontal, 2:vertical)\n", mirror);
    printf("  Recolor: %s (value: 0x%08X)\n",
           recolor_en ? "enabled" : "disabled", recolor_value);
    printf("  Color Key: %s (value: 0x%08X)\n",
           colorkey_en ? "enabled" : "disabled", colorkey_value);
    printf("\n");

    if (artvg_blit(vg, src, &dst, NULL, &ctrl, &blit_ctl) != ARTVG_SUCCESS) {
        printf("Failed to execute blit operation\n");
        goto cleanup;
    }

    artvg_dump_cmd(vg);

    if (artvg_flush(vg) != ARTVG_SUCCESS) {
        printf("Failed to flush buffer\n");
        goto cleanup;
    }

    if (artvg_wait_finish(vg) != ARTVG_SUCCESS) {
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

    if (artvg_remove_dma_buf(vg, &dst) != ARTVG_SUCCESS) {
        printf("Failed to remove DMA FD\n");
        goto cleanup;
    }

    printf("Test completed successfully. Press Enter to exit...\n");
    getchar();

cleanup:
    dma_buf_unmap(src, src_mmap);
    if (src)
        artvg_free(vg, src);
    drm_device_close(&drm_dev);
    if (vg)
        artvg_destroy(vg);

    return 0;
}
