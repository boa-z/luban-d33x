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

enum fill_type {
    FILL_SOLID = 0,
    FILL_GRADIENT,
};

struct fill_params {
    int fill_type;
    unsigned int color;
    int direction;
    unsigned int color1, color2;
    int crop_en, crop_x, crop_y, crop_w, crop_h;
};

void show_usage(const char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("\nFill type options:\n");
    printf("  --fill-type <solid|gradient>  Fill type (default: gradient)\n");

    printf("\nSolid fill options:\n");
    printf("  --color <hex>                 Solid fill color (default: 0xFFFFFFFF)\n");

    printf("\nGradient fill options:\n");
    printf("  --direction <h|v>             Gradient direction (default: h)\n");
    printf("  --color1 <0xAARRGGBB>         Start color (default: 0xFFFF0000 red)\n");
    printf("  --color2 <0xAARRGGBB>         End color (default: 0xFF0000FF blue)\n");

    printf("\nCrop options:\n");
    printf("  --crop-en <0|1>               Crop enable (default: 0, full screen)\n");
    printf("  --crop-x <value>              Crop X position (default: 0)\n");
    printf("  --crop-y <value>              Crop Y position (default: 0)\n");
    printf("  --crop-w <value>              Crop width (default: 0, full width)\n");
    printf("  --crop-h <value>              Crop height (default: 0, full height)\n");

    printf("\n  --help                        Show this help message\n");
}

static void dump_probe_pixels(drm_dev_t *drm_dev, struct mpp_buf *dst)
{
    static const int points[][2] = {
        {100, 100}, {512, 300}, {900, 500}, {512, 100},
    };

    void *map = drm_framebuffer_get_map(drm_dev, 0);
    if (!map) {
        printf("probe: framebuffer map failed\n");
        return;
    }

    for (int i = 0; i < 4; i++) {
        uint32_t *p = (uint32_t *)((uint8_t *)map + points[i][1] * dst->stride[0]) + points[i][0];
        printf("[probe] (%3d,%3d) = 0x%08X\n", points[i][0], points[i][1], *p);
    }
}

static int parse_arguments(int argc, char **argv, struct fill_params *p)
{
    enum {
        OPT_FILL_TYPE = 1,
        OPT_COLOR,
        OPT_DIRECTION,
        OPT_COLOR1,
        OPT_COLOR2,
        OPT_CROP_EN,
        OPT_CROP_X,
        OPT_CROP_Y,
        OPT_CROP_W,
        OPT_CROP_H,
    };

    static struct option long_options[] = {
        {"fill-type", required_argument, 0, OPT_FILL_TYPE},
        {"color", required_argument, 0, OPT_COLOR},
        {"direction", required_argument, 0, OPT_DIRECTION},
        {"color1", required_argument, 0, OPT_COLOR1},
        {"color2", required_argument, 0, OPT_COLOR2},
        {"crop-en", required_argument, 0, OPT_CROP_EN},
        {"crop-x", required_argument, 0, OPT_CROP_X},
        {"crop-y", required_argument, 0, OPT_CROP_Y},
        {"crop-w", required_argument, 0, OPT_CROP_W},
        {"crop-h", required_argument, 0, OPT_CROP_H},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    p->fill_type = FILL_GRADIENT;
    p->color = 0xFFFFFFFF;
    p->direction = 0;
    p->color1 = 0xFFFF0000;
    p->color2 = 0xFF0000FF;

    int opt;
    int option_index = 0;

    while ((opt = getopt_long(argc, argv, "h", long_options, &option_index)) != -1) {
        switch (opt) {
        case OPT_FILL_TYPE:
            if (strncmp(optarg, "solid", strlen("solid")) == 0 && optarg[strlen("solid")] == '\0')
                p->fill_type = FILL_SOLID;
            else if (strncmp(optarg, "gradient", strlen("gradient")) == 0 && optarg[strlen("gradient")] == '\0')
                p->fill_type = FILL_GRADIENT;
            else {
                printf("Invalid fill type: %s (expect solid|gradient)\n", optarg);
                return -1;
            }
            break;
        case OPT_COLOR:
            p->color = strtoul(optarg, NULL, 0);
            break;
        case OPT_DIRECTION:
            if (optarg[0] == 'h' && optarg[1] == '\0')
                p->direction = 0;
            else if (optarg[0] == 'v' && optarg[1] == '\0')
                p->direction = 1;
            else {
                printf("Invalid direction: %s (expect h|v)\n", optarg);
                return -1;
            }
            break;
        case OPT_COLOR1:
            p->color1 = strtoul(optarg, NULL, 0);
            break;
        case OPT_COLOR2:
            p->color2 = strtoul(optarg, NULL, 0);
            break;
        case OPT_CROP_EN:
            p->crop_en = atoi(optarg);
            break;
        case OPT_CROP_X:
            p->crop_x = atoi(optarg);
            break;
        case OPT_CROP_Y:
            p->crop_y = atoi(optarg);
            break;
        case OPT_CROP_W:
            p->crop_w = atoi(optarg);
            break;
        case OPT_CROP_H:
            p->crop_h = atoi(optarg);
            break;
        case 'h':
            show_usage(argv[0]);
            return 1;

        default:
            return -1;
        }
    }

    return 0;
}

static void print_fill_info(const struct fill_params *p)
{
    printf("=== GE Fill Test Configuration ===\n");
    printf("Fill type: %s\n", p->fill_type == FILL_SOLID ? "solid" : "gradient");

    if (p->fill_type == FILL_SOLID) {
        printf("Color: 0x%08X\n", p->color);
    } else {
        printf("Direction: %s\n", p->direction ? "vertical" : "horizontal");
        printf("Start color: 0x%08X\n", p->color1);
        printf("End color: 0x%08X\n", p->color2);
    }

    printf("Crop: en=%d (%d, %d, %d, %d)\n",
           p->crop_en, p->crop_x, p->crop_y, p->crop_w, p->crop_h);
    printf("===================================\n");
}

int main(int argc, char **argv)
{
    struct mpp_ge *ge = NULL;
    struct mpp_buf dst = {0};
    drm_dev_t drm_dev = {0};
    struct fill_params p = {0};

    int ret = parse_arguments(argc, argv, &p);
    if (ret == 1)
        return 0;
    if (ret == -1) {
        printf("Argument parsing error\n");
        return -1;
    }

    ge = mpp_ge_open();
    if (!ge) {
        printf("Failed to open ge adapter\n");
        goto cleanup;
    }

    if (drm_device_open(&drm_dev, "/dev/dri/card0", -1) != 0) {
        printf("Failed to open DRM device\n");
        goto cleanup;
    }

    if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &dst) != 0) {
        printf("Failed to convert DRM buffer to MPP buffer\n");
        goto cleanup;
    }

    if (mpp_ge_add_dmabuf(ge, dst.fd[0]) != 0) {
        printf("Failed to add DMA FD\n");
        goto cleanup;
    }

    print_fill_info(&p);

    struct ge_fillrect fill = {0};
    fill.dst_buf = dst;
    if (p.crop_en) {
        fill.dst_buf.crop_en = 1;
        fill.dst_buf.crop.x = p.crop_x;
        fill.dst_buf.crop.y = p.crop_y;
        fill.dst_buf.crop.width = p.crop_w ? p.crop_w : dst.size.width;
        fill.dst_buf.crop.height = p.crop_h ? p.crop_h : dst.size.height;
    }

    if (p.fill_type == FILL_SOLID) {
        fill.type = GE_NO_GRADIENT;
        fill.start_color = p.color;
    } else {
        fill.type = p.direction ? GE_V_LINEAR_GRADIENT : GE_H_LINEAR_GRADIENT;
        fill.start_color = p.color1;
        fill.end_color = p.color2;
    }

    if (mpp_ge_fillrect(ge, &fill) != 0) {
        printf("Failed to execute fillrect operation\n");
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

    dump_probe_pixels(&drm_dev, &dst);

    printf("Test completed successfully. Press Enter to exit...\n");
    getchar();

cleanup:
    if (ge && dst.fd[0] >= 0)
        mpp_ge_rm_dmabuf(ge, dst.fd[0]);
    drm_device_close(&drm_dev);
    if (ge)
        mpp_ge_close(ge);

    return 0;
}
