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
#include <sys/mman.h>
#include <linux/dma-buf.h>
#include "artvg.h"
#include "vg_drm.h"
#include "dma_allocator.h"

#define FUNC_COUNT 5

struct test_ctx {
    artvg_t *vg;
    drm_dev_t drm_dev;
    struct mpp_buf drm_buf;
    int width;
    int height;
    int drm_width;
    int drm_height;
    int func_count;
};

typedef int (*test_func_t)(struct test_ctx *ctx);

struct func_entry {
    const char *name;
    test_func_t handler;
};

static int test_gradient(struct test_ctx *ctx);
static int test_blit(struct test_ctx *ctx);
static int test_path(struct test_ctx *ctx);
static int test_affine(struct test_ctx *ctx);
static int test_projective(struct test_ctx *ctx);

static struct func_entry funcs[] = {
    {"gradient", test_gradient},
    {"blit", test_blit},
    {"path", test_path},
    {"affine", test_affine},
    {"projective", test_projective},
};

static const char *func_names[FUNC_COUNT] = {"gradient", "blit", "path",
                                             "affine", "projective"};

static void show_usage(const char *program_name)
{
    printf("Usage: %s [options]\n", program_name);
    printf("\nOptions:\n");
    printf("  --width <value>       Test buffer width (default: DRM display width)\n");
    printf("  --height <value>      Test buffer height (default: DRM display height)\n");
    printf("  --function <name>     Test function, comma-separated or repeated:\n");
    printf("                        gradient, blit, path, affine, projective (default: all)\n");
    printf("  --help                Display this help information\n");
    printf("\nCommon resolutions:\n");
    printf("  1920x1080  1280x720  800x480  4096x256  256x4096\n");
    printf("\nExamples:\n");
    printf("  %s --width 4096 --height 256 --function gradient\n", program_name);
    printf("  %s --function gradient,blit\n", program_name);
}

static int parse_functions(const char *arg, int *selected, int *count)
{
    char *copy = strdup(arg);
    char *saveptr = NULL;
    char *token = strtok_r(copy, ",", &saveptr);
    int ok = 1;

    while (token) {
        int matched = 0;
        for (int i = 0; i < FUNC_COUNT; i++) {
            size_t len = strlen(func_names[i]);
            if (strncmp(token, func_names[i], len) == 0 && token[len] == '\0') {
                if (!selected[i]) {
                    selected[i] = 1;
                    (*count)++;
                }
                matched = 1;
                break;
            }
        }
        if (!matched) {
            printf("Unknown function: %s\n", token);
            ok = 0;
            break;
        }
        token = strtok_r(NULL, ",", &saveptr);
    }
    free(copy);
    return ok ? 0 : -1;
}

static int parse_arguments(int argc, char **argv, int *width, int *height,
                           int *selected, int *count)
{
    enum {
        OPT_WIDTH = 1,
        OPT_HEIGHT,
        OPT_FUNCTION,
        OPT_HELP,
    };

    static struct option long_options[] = {
        {"width", required_argument, 0, OPT_WIDTH},
        {"height", required_argument, 0, OPT_HEIGHT},
        {"function", required_argument, 0, OPT_FUNCTION},
        {"help", no_argument, 0, OPT_HELP},
        {0, 0, 0, 0}
    };

    int opt;
    int option_index = 0;
    int func_specified = 0;

    while ((opt = getopt_long(argc, argv, "", long_options, &option_index)) != -1) {
        if (opt == '?')
            return -1;

        switch (opt) {
        case OPT_WIDTH:
            *width = atoi(optarg);
            break;
        case OPT_HEIGHT:
            *height = atoi(optarg);
            break;
        case OPT_FUNCTION:
            if (!func_specified) {
                memset(selected, 0, sizeof(int) * FUNC_COUNT);
                *count = 0;
                func_specified = 1;
            }
            if (parse_functions(optarg, selected, count) != 0)
                return -1;
            break;
        case OPT_HELP:
            return 1;
        default:
            return -1;
        }
    }
    return 0;
}

static void display_wait(int count)
{
    if (count == 1) {
        printf("Press Enter to continue...\n");
        getchar();
    } else {
        usleep(1000000);
    }
}

static void clear_drm_buffer(struct test_ctx *ctx)
{
    uint8_t *map = drm_framebuffer_get_map(&ctx->drm_dev, 0);
    if (map) {
        memset(map, 0, ctx->drm_buf.stride[0] * ctx->drm_height);
    }
}

static void verify_drm_pixels(struct test_ctx *ctx, int tx, int ty,
                              int out_w, int out_h)
{
    uint32_t *p = (uint32_t *)drm_framebuffer_get_map(&ctx->drm_dev, 0);
    uint32_t stride = ctx->drm_buf.stride[0] / 4;
    int nonzero = 0;
    int total = 0;
    int edge_nonzero = 0;
    uint32_t center = 0;
    int bb_x0 = ctx->drm_width, bb_y0 = ctx->drm_height;
    int bb_x1 = 0, bb_y1 = 0;

    if (!p) {
        printf("Pixel check: cannot map DRM buffer\n");
        return;
    }

    for (int y = ty; y < ty + out_h; y++) {
        for (int x = tx; x < tx + out_w; x++) {
            if (p[y * stride + x])
                nonzero++;
            total++;
        }
    }
    for (int y = 0; y < ctx->drm_height; y++) {
        for (int x = 0; x < ctx->drm_width; x++) {
            if (!p[y * stride + x])
                continue;
            if (y >= ty && y < ty + out_h && x >= tx && x < tx + out_w)
                continue;
            edge_nonzero++;
            if (x < bb_x0) bb_x0 = x;
            if (x > bb_x1) bb_x1 = x;
            if (y < bb_y0) bb_y0 = y;
            if (y > bb_y1) bb_y1 = y;
        }
    }
    center = p[(ty + out_h / 2) * stride + (tx + out_w / 2)];

    int pass = (total > 0) && (nonzero * 100 / total > 50) && center;
    printf("Pixel check: region %dx%d at (%d,%d), nonzero %d/%d (%.1f%%), "
           "edge nonzero %d bbox(%d,%d)-(%d,%d), center 0x%08X => %s\n",
           out_w, out_h, tx, ty, nonzero, total,
           total ? (float)nonzero * 100 / total : 0.0f,
           edge_nonzero, bb_x0, bb_y0, bb_x1, bb_y1, center,
           pass ? "PASS" : "FAIL");
}

static int display_to_drm(struct test_ctx *ctx, struct mpp_buf *src)
{
    artvg_matrix_t matrix;
    artvg_ctrl_t ctrl = {0};
    artvg_transform_edge_t edge = {0};

    clear_drm_buffer(ctx);

    float scale_x = (float)ctx->drm_width / ctx->width;
    float scale_y = (float)ctx->drm_height / ctx->height;
    float scale = scale_x < scale_y ? scale_x : scale_y;

    int out_w = (int)(ctx->width * scale);
    int out_h = (int)(ctx->height * scale);
    int tx = (ctx->drm_width - out_w) / 2;
    int ty = (ctx->drm_height - out_h) / 2;

    artvg_matrix_identity(&matrix);
    artvg_matrix_scale(scale, scale, &matrix);

    ctx->drm_buf.crop_en = 1;
    ctx->drm_buf.crop.x = tx;
    ctx->drm_buf.crop.y = ty;
    ctx->drm_buf.crop.width = tx + out_w;
    ctx->drm_buf.crop.height = ty + out_h;

    artvg_error_t err = artvg_affine(ctx->vg, src, &ctx->drm_buf, NULL,
                                     &matrix, &ctrl, &edge);
    if (err != ARTVG_SUCCESS) {
        printf("Affine scale failed: %d\n", err);
        return -1;
    }

    if (artvg_flush(ctx->vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(ctx->vg) != ARTVG_SUCCESS) {
        printf("Flush or wait failed\n");
        return -1;
    }

    if (drm_buffer_flush(&ctx->drm_dev, 0) != 0) {
        printf("Failed to flush DRM buffer\n");
        return -1;
    }

    if (drm_wait_vsync(&ctx->drm_dev) != 0) {
        printf("Failed to wait vsync\n");
        return -1;
    }

    verify_drm_pixels(ctx, tx, ty, out_w, out_h);
    display_wait(ctx->func_count);
    return 0;
}

static int dma_buf_mmap(struct mpp_buf *buf, void **map)
{
    size_t map_size = buf->stride[0] * buf->size.height;
    void *mem = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED,
                     buf->fd[0], 0);
    if (mem == MAP_FAILED) {
        printf("mmap failed for fd[0]\n");
        return -1;
    }

    memset(mem, 0, map_size);
    dmabuf_sync(buf->fd[0], CACHE_FLUSH);
    *map = mem;
    return 0;
}

static void dma_buf_unmap(struct mpp_buf *buf, void *map)
{
    if (map)
        munmap(map, buf->stride[0] * buf->size.height);
}

static void fill_cpu_pattern(struct mpp_buf *buf, void *map)
{
    uint32_t *p = (uint32_t *)map;
    uint32_t stride = buf->stride[0] / 4;
    int width = buf->size.width;
    int height = buf->size.height;
    uint32_t bars[7] = {0xFFFF0000, 0xFFFF8000, 0xFFFFFF00, 0xFF00FF00,
                        0xFF00FFFF, 0xFF0000FF, 0xFFFF00FF};
    int bar_h = height / 8;
    int bar_w = width / 7;

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (y >= height - bar_h) {
                int seg = x / bar_w;
                p[y * stride + x] = bars[seg > 6 ? 6 : seg];
            } else {
                int t = x * 255 / width;
                p[y * stride + x] = 0xFF000000 | (t << 16) | (t << 8) | (255 - t);
            }
        }
    }
    dmabuf_sync(buf->fd[0], CACHE_FLUSH);
}

static int test_gradient(struct test_ctx *ctx)
{
    struct mpp_buf *tgt = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!tgt)
        return 1;

    artvg_ctrl_t ctrl = {0};
    artvg_gradient_t gradient = {0};

    gradient.start.x = 0;
    gradient.start.y = 0;
    gradient.end.x = ctx->width;
    gradient.end.y = ctx->height;
    gradient.colors[0] = 0xFFFF0000;
    gradient.colors[1] = 0xFF0000FF;
    gradient.stops[0] = 0;
    gradient.stops[1] = 255;
    gradient.count = 2;
    gradient.precision = ARTVG_GRADIENT_PRECISION_256;
    gradient.spread = ARTVG_GRADIENT_SPREAD_PAD;

    artvg_error_t err = artvg_fill_gradient(ctx->vg, tgt, &ctrl, &gradient);
    if (err != ARTVG_SUCCESS) {
        printf("Gradient fill failed: %d\n", err);
        goto out;
    }

    if (artvg_flush(ctx->vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(ctx->vg) != ARTVG_SUCCESS) {
        printf("Gradient flush or wait failed\n");
        goto out;
    }

    display_to_drm(ctx, tgt);

out:
    artvg_free(ctx->vg, tgt);
    return 0;
}

static int test_blit(struct test_ctx *ctx)
{
    struct mpp_buf *src = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!src)
        return 1;
    struct mpp_buf *tgt = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!tgt) {
        artvg_free(ctx->vg, src);
        return 1;
    }

    void *map = NULL;
    if (dma_buf_mmap(src, &map) != 0) {
        artvg_free(ctx->vg, src);
        artvg_free(ctx->vg, tgt);
        return -1;
    }
    fill_cpu_pattern(src, map);
    dma_buf_unmap(src, map);

    artvg_ctrl_t ctrl = {0};
    artvg_blit_ctl_t blit_ctl = {0};

    artvg_error_t err = artvg_blit(ctx->vg, src, tgt, NULL, &ctrl, &blit_ctl);
    if (err != ARTVG_SUCCESS) {
        printf("Blit failed: %d\n", err);
        goto out;
    }

    if (artvg_flush(ctx->vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(ctx->vg) != ARTVG_SUCCESS) {
        printf("Blit flush or wait failed\n");
        goto out;
    }

    display_to_drm(ctx, tgt);

out:
    artvg_free(ctx->vg, src);
    artvg_free(ctx->vg, tgt);
    return 0;
}

static int test_path(struct test_ctx *ctx)
{
    struct mpp_buf *tgt = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!tgt)
        return 1;

    float w = ctx->width;
    float h = ctx->height;

    artvg_path_t *path = artvg_path_allocate(ctx->vg);
    if (!path) {
        artvg_free(ctx->vg, tgt);
        return 1;
    }

    artvg_path_move_to(ctx->vg, path, 0.05f * w, 0.90f * h);
    artvg_path_line_to(ctx->vg, path, 0.95f * w, 0.90f * h);
    artvg_path_quad_to(ctx->vg, path, 0.98f * w, 0.45f * h,
                       0.90f * w, 0.10f * h);
    artvg_path_cubic_to(ctx->vg, path, 0.70f * w, 0.02f * h,
                        0.30f * w, 0.02f * h, 0.10f * w, 0.10f * h);
    artvg_path_quad_to(ctx->vg, path, 0.02f * w, 0.45f * h,
                       0.05f * w, 0.90f * h);

    if (artvg_path_finish(ctx->vg, path) != ARTVG_SUCCESS) {
        printf("Path finish failed\n");
        goto out;
    }

    artvg_ctrl_t ctrl = {0};
    artvg_gradient_t gradient = {0};
    artvg_vector_ctl_t vector_ctl = {0};
    artvg_matrix_t matrix;

    gradient.colors[0] = 0xFF00FF00;
    gradient.stops[0] = 0;
    gradient.count = 1;
    vector_ctl.fill_rule = ARTVG_FILL_NON_ZERO;
    vector_ctl.curve_flat_limit = 10;
    artvg_matrix_identity(&matrix);

    artvg_error_t err = artvg_draw_path(ctx->vg, tgt, path, &matrix, &ctrl,
                                        &gradient, &vector_ctl);
    if (err != ARTVG_SUCCESS) {
        printf("Draw path failed: %d\n", err);
        goto out;
    }

    if (artvg_flush(ctx->vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(ctx->vg) != ARTVG_SUCCESS) {
        printf("Path flush or wait failed\n");
        goto out;
    }

    display_to_drm(ctx, tgt);

out:
    artvg_path_free(ctx->vg, path);
    artvg_free(ctx->vg, tgt);
    return 0;
}

static int test_affine(struct test_ctx *ctx)
{
    struct mpp_buf *src = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!src)
        return 1;

    void *map = NULL;
    if (dma_buf_mmap(src, &map) != 0) {
        artvg_free(ctx->vg, src);
        return -1;
    }
    fill_cpu_pattern(src, map);
    dma_buf_unmap(src, map);

    display_to_drm(ctx, src);

    artvg_free(ctx->vg, src);
    return 0;
}

static int test_projective(struct test_ctx *ctx)
{
    struct mpp_buf *src = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!src)
        return 1;
    struct mpp_buf *tgt = artvg_allocate(ctx->vg, ctx->width, ctx->height,
                                         MPP_FMT_ARGB_8888);
    if (!tgt) {
        artvg_free(ctx->vg, src);
        return 1;
    }

    void *map = NULL;
    if (dma_buf_mmap(src, &map) != 0) {
        artvg_free(ctx->vg, src);
        artvg_free(ctx->vg, tgt);
        return -1;
    }
    fill_cpu_pattern(src, map);
    dma_buf_unmap(src, map);

    artvg_matrix_t matrix;
    artvg_transform_edge_t edge = {0};
    artvg_ctrl_t ctrl = {0};
    artvg_projective_t *projective = NULL;

    artvg_matrix_identity(&matrix);
    artvg_matrix_scale(0.95f, 0.95f, &matrix);
    artvg_matrix_perspective(0.0004f, 0.0004f, &matrix);

    projective = artvg_projective_allocate(
        ctx->vg, &matrix, &edge,
        ARTVG_PROJECTIVE_LUT_MOD_S16_8,
        ARTVG_PROJECTIVE_LUT_BLOCK_16X16,
        ARTVG_PROJECTIVE_OUT_BLK_MODE_16X16,
        ctx->width, ctx->height);
    if (!projective) {
        printf("Projective LUT allocate failed\n");
        goto out;
    }

    artvg_error_t err = artvg_projective2(ctx->vg, src, tgt, tgt,
                                          &ctrl, projective);
    if (err != ARTVG_SUCCESS) {
        printf("Projective transform failed: %d\n", err);
        goto out;
    }

    if (artvg_flush(ctx->vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(ctx->vg) != ARTVG_SUCCESS) {
        printf("Projective flush or wait failed\n");
        goto out;
    }

    display_to_drm(ctx, tgt);

out:
    if (projective)
        artvg_projective_free(ctx->vg, projective);
    artvg_free(ctx->vg, src);
    artvg_free(ctx->vg, tgt);
    return 0;
}

int main(int argc, char **argv)
{
    struct test_ctx ctx = {0};
    int selected[FUNC_COUNT] = {1, 1, 1, 1, 1};
    int width = 0;
    int height = 0;
    int func_count = FUNC_COUNT;
    int drm_fd_added = 0;
    int drm_opened = 0;

    printf("=== ARTVG Multi Resolution Test ===\n");

    int ret = parse_arguments(argc, argv, &width, &height, selected, &func_count);
    if (ret == 1) {
        show_usage(argv[0]);
        return 0;
    }
    if (ret == -1) {
        show_usage(argv[0]);
        return -1;
    }

    ctx.vg = artvg_create();
    if (!ctx.vg) {
        printf("Failed to open ARTVG device\n");
        return -1;
    }

    if (drm_device_open(&ctx.drm_dev, "/dev/dri/card0", -1) != 0) {
        printf("Failed to open DRM device\n");
        goto cleanup;
    }
    drm_opened = 1;

    if (drm_buffer_to_mpp_buffer(&ctx.drm_dev, 0, &ctx.drm_buf) != 0) {
        printf("Failed to get DRM buffer\n");
        goto cleanup;
    }

    ctx.drm_width = ctx.drm_buf.size.width;
    ctx.drm_height = ctx.drm_buf.size.height;
    ctx.width = width ? width : ctx.drm_width;
    ctx.height = height ? height : ctx.drm_height;
    ctx.func_count = func_count;

    printf("Test resolution: %dx%d, DRM: %dx%d\n", ctx.width, ctx.height,
           ctx.drm_width, ctx.drm_height);
    printf("Functions:");
    for (int i = 0; i < FUNC_COUNT; i++)
        if (selected[i])
            printf(" %s", func_names[i]);
    printf("\n");

    if (artvg_add_dma_buf(ctx.vg, &ctx.drm_buf) != ARTVG_SUCCESS) {
        printf("Failed to add DRM DMA FD\n");
        goto cleanup;
    }
    drm_fd_added = 1;

    int idx = 0;
    for (int i = 0; i < FUNC_COUNT; i++) {
        if (!selected[i])
            continue;
        idx++;

        printf("\n[%d/%d] %s %dx%d\n", idx, func_count, func_names[i],
               ctx.width, ctx.height);
        if (funcs[i].handler(&ctx) == 1) {
            printf("Memory insufficient: cannot allocate %dx%d buffer\n",
                   ctx.width, ctx.height);
            break;
        }
    }

    printf("\nAll tests completed! Press Enter to exit...\n");
    getchar();

cleanup:
    if (drm_fd_added)
        artvg_remove_dma_buf(ctx.vg, &ctx.drm_buf);
    if (drm_opened)
        drm_device_close(&ctx.drm_dev);
    if (ctx.vg)
        artvg_destroy(ctx.vg);
    return 0;
}
