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
#include <math.h>
#include <unistd.h>
#include <stdint.h>
#include "mpp_ge.h"
#include "vg_drm.h"
#include "dma_allocator.h"
#include "image_array.h"
#include "ge_mem.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#define S2_12_SCALE  4096.0f

extern const image_dsc_t alpha_baby_card_240x120;

static int dma_buf_mmap(struct mpp_buf *buf, void *map[])
{
    for (int i = 0; i < 3; i++) {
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
        dmabuf_sync(buf->fd[i], CACHE_FLUSH);
        map[i] = map_mem;
    }

    return 0;
}

static void dma_buf_unmap(struct mpp_buf *buf, void *map[])
{
    if (!buf || !map)
        return;

    for (int i = 0; i < 3; i++) {
        if (map[i] && buf->fd[i] >= 0) {
            size_t map_size = buf->stride[i] * buf->size.height;
            munmap(map[i], map_size);
            map[i] = NULL;
        }
    }
}

/* Parse comma-separated float list */
static int parse_float_list(const char *str, float *values, int max_count)
{
    char *token;
    char *str_copy = strdup(str);
    char *saveptr = NULL;
    int count = 0;

    if (!str_copy) return -1;

    token = strtok_r(str_copy, ",", &saveptr);
    while (token && count < max_count) {
        values[count++] = atof(token);
        token = strtok_r(NULL, ",", &saveptr);
    }

    free(str_copy);
    return count;
}

/* Parse comma-separated integer list */
static int parse_int_list(const char *str, int *values, int max_count)
{
    char *token;
    char *str_copy = strdup(str);
    char *saveptr = NULL;
    int count = 0;

    if (!str_copy) return -1;

    token = strtok_r(str_copy, ",", &saveptr);
    while (token && count < max_count) {
        values[count++] = atoi(token);
        token = strtok_r(NULL, ",", &saveptr);
    }

    free(str_copy);
    return count;
}

static void dump_probe_pixels(drm_dev_t *drm_dev, struct mpp_buf *dst)
{
    static const int points[][2] = {
        {50, 50}, {120, 60}, {200, 100}, {50, 100},
    };
    void *map = drm_framebuffer_get_map(drm_dev, 0);
    if (!map) { printf("probe: framebuffer map failed\n"); return; }
    for (int i = 0; i < 4; i++) {
        uint32_t *p = (uint32_t *)((uint8_t *)map + points[i][1] * dst->stride[0]) + points[i][0];
        printf("[probe] (%3d,%3d) = 0x%08X\n", points[i][0], points[i][1], *p);
    }
}

void show_usage(const char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("\n=== Rotation Parameters ===\n");
    printf("  --rotate <angle>      Rotation angle in degrees (default: 45.0)\n");
    printf("  --center <cx,cy>      Rotation center point (default: source image center)\n");

    printf("\n=== Source Image Parameters ===\n");
    printf("  --src-crop <x,y,w,h>  Source crop region (default: 0,0,240,120)\n");

    printf("\n=== Destination Image Parameters ===\n");
    printf("  --dst-crop <x,y,w,h>  Destination crop region (default: no crop)\n");

    printf("\n=== Help ===\n");
    printf("  --help                Show this help message\n");

    printf("\n=== Examples ===\n");
    printf("  %s --rotate 90.0\n", program_name);
    printf("  %s --rotate 30.0 --center 120,60 --src-crop 0,0,200,100\n", program_name);
}

int main(int argc, char **argv)
{
    struct mpp_ge *ge = NULL;
    struct ge_buf *src = NULL;
    struct mpp_buf dst = {0};
    drm_dev_t drm_dev = {0};
    void *src_mmap[3] = {NULL};

    float rotate_angle = 45.0f;
    float center[2] = {0.0f, 0.0f};
    int center_specified = 0;

    int src_crop[4] = {0, 0, 0, 0};
    int src_crop_en = 0;

    int dst_crop[4] = {0, 0, 0, 0};
    int dst_crop_en = 0;

    static struct option long_options[] = {
        {"rotate", required_argument, 0, 0},
        {"center", required_argument, 0, 0},
        {"src-crop", required_argument, 0, 0},
        {"dst-crop", required_argument, 0, 0},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    int option_index = 0;

    while (1) {
        opt = getopt_long(argc, argv, "h", long_options, &option_index);
        if (opt == -1)
            break;

        switch (opt) {
        case 0:
            if (strncmp(long_options[option_index].name, "rotate", strlen("rotate")) == 0) {
                rotate_angle = atof(optarg);
            } else if (strncmp(long_options[option_index].name, "center", strlen("center")) == 0) {
                if (parse_float_list(optarg, center, 2) != 2) {
                    printf("Error: Center point requires 2 comma-separated floats\n");
                    return -1;
                }
                center_specified = 1;
            } else if (strncmp(long_options[option_index].name, "src-crop", strlen("src-crop")) == 0) {
                if (parse_int_list(optarg, src_crop, 4) == 4) {
                    src_crop_en = 1;
                } else {
                    printf("Error: Source crop requires 4 comma-separated integers\n");
                    return -1;
                }
            } else if (strncmp(long_options[option_index].name, "dst-crop", strlen("dst-crop")) == 0) {
                if (parse_int_list(optarg, dst_crop, 4) == 4) {
                    dst_crop_en = 1;
                } else {
                    printf("Error: Destination crop requires 4 comma-separated integers\n");
                    return -1;
                }
            }
            break;

        case 'h':
            show_usage(argv[0]);
            return 0;

        default:
            printf("Unknown option, use --help for usage\n");
            return -1;
        }
    }

    memset(&dst, 0, sizeof(dst));
    dst.fd[0] = -1;
    dst.fd[1] = -1;
    dst.fd[2] = -1;

    ge = mpp_ge_open();
    if (!ge) {
        printf("Failed to open ge adapter\n");
        goto cleanup;
    }

    if (ge_dmabuf_open() != 0) {
        printf("Failed to open dma heap\n");
        goto cleanup;
    }

    src = ge_buf_malloc(240, 120, MPP_FMT_ARGB_8888);
    if (!src) {
        printf("Failed to allocate source buffer\n");
        goto cleanup;
    }

    if (dma_buf_mmap(&src->buf, src_mmap) != 0) {
        printf("Failed to map buffer memory\n");
        goto cleanup;
    }

    if (image_array_read(&alpha_baby_card_240x120, src_mmap[0],
                         src->buf.size.height * src->buf.stride[0]) != 0) {
        printf("Failed to load source image\n");
        goto cleanup;
    }
    dmabuf_sync(src->buf.fd[0], CACHE_FLUSH);

    if (mpp_ge_add_dmabuf(ge, src->buf.fd[0]) != 0) {
        printf("Failed to add DMA FD for src\n");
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
        printf("Failed to add DMA FD for dst\n");
        goto cleanup;
    }

    int src_width = src->buf.size.width;
    int src_height = src->buf.size.height;

    if (!center_specified) {
        center[0] = src_width / 2.0f;
        center[1] = src_height / 2.0f;
    }

    if (!src_crop_en) {
        src_crop[0] = 0;
        src_crop[1] = 0;
        src_crop[2] = src_width;
        src_crop[3] = src_height;
    }

    printf("=== ArtVG GE Rotate Test ===\n");
    printf("Rotation: %.2f degrees\n", rotate_angle);
    printf("Center point: (%.2f, %.2f)\n", center[0], center[1]);
    printf("Source crop: x=%d y=%d w=%d h=%d\n",
           src_crop[0], src_crop[1], src_crop[2], src_crop[3]);
    if (dst_crop_en) {
        printf("Destination crop: x=%d y=%d w=%d h=%d\n",
               dst_crop[0], dst_crop[1], dst_crop[2], dst_crop[3]);
    } else {
        printf("Destination crop: none\n");
    }
    printf("==============================\n");

    struct ge_rotation rot = {0};
    double rad = rotate_angle * M_PI / 180.0;

    rot.src_buf = src->buf;
    rot.src_buf.crop_en = 1;
    rot.src_buf.crop.x = src_crop[0];
    rot.src_buf.crop.y = src_crop[1];
    rot.src_buf.crop.width = src_crop[2];
    rot.src_buf.crop.height = src_crop[3];

    rot.dst_buf = dst;
    if (dst_crop_en) {
        rot.dst_buf.crop_en = 1;
        rot.dst_buf.crop.x = dst_crop[0];
        rot.dst_buf.crop.y = dst_crop[1];
        rot.dst_buf.crop.width = dst_crop[2];
        rot.dst_buf.crop.height = dst_crop[3];
    }

    rot.src_rot_center.x = center[0];
    rot.src_rot_center.y = center[1];
    rot.dst_rot_center.x = center[0];
    rot.dst_rot_center.y = center[1];
    rot.angle_sin = (int)(sin(rad) * S2_12_SCALE);
    rot.angle_cos = (int)(cos(rad) * S2_12_SCALE);

    if (mpp_ge_rotate(ge, &rot) != 0) {
        printf("Failed to execute rotate operation\n");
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
    if (src) {
        if (ge)
            mpp_ge_rm_dmabuf(ge, src->buf.fd[0]);
        dma_buf_unmap(&src->buf, src_mmap);
        ge_buf_free(src);
    }
    ge_dmabuf_close();
    drm_device_close(&drm_dev);
    if (ge)
        mpp_ge_close(ge);

    return 0;
}
