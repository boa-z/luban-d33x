// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_artvg.h"

#include <linux/dma-buf.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "artvg.h"
#include "video_plane.h"

#define FR_ARTVG_SIZE 320
#define FR_ARTVG_SLOTS 3

struct fr_artvg_output {
    struct mpp_buf *buf;
    uint8_t *map;
    size_t bytes;
};

struct fr_artvg_state {
    artvg_t *vg;
    struct mpp_buf *src;
    uint8_t *source_map[2];
    size_t source_bytes;
    struct fr_artvg_output output[FR_ARTVG_SLOTS];
    int source_width;
    int source_height;
};

static struct fr_artvg_state g_artvg;

static int sync_fd(int fd, uint64_t flags)
{
    struct dma_buf_sync sync = {.flags = flags};
    return ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
}

int fr_artvg_init(int source_width, int source_height)
{
    int slot;

    memset(&g_artvg, 0, sizeof(g_artvg));
    g_artvg.source_width = source_width;
    g_artvg.source_height = source_height;
    g_artvg.vg = artvg_create();
    if (!g_artvg.vg)
        return -1;
    g_artvg.src = artvg_allocate(g_artvg.vg, source_width,
                                 source_height, MPP_FMT_NV16);
    if (!g_artvg.src)
        goto fail;
    g_artvg.source_bytes = (size_t)source_width * source_height;
    for (slot = 0; slot < 2; ++slot) {
        g_artvg.source_map[slot] = mmap(NULL, g_artvg.source_bytes,
                                        PROT_READ | PROT_WRITE, MAP_SHARED,
                                        g_artvg.src->fd[slot], 0);
        if (g_artvg.source_map[slot] == MAP_FAILED) {
            g_artvg.source_map[slot] = NULL;
            goto fail;
        }
    }
    for (slot = 0; slot < FR_ARTVG_SLOTS; ++slot) {
        struct fr_artvg_output *output = &g_artvg.output[slot];

        output->buf = artvg_allocate(g_artvg.vg, FR_ARTVG_SIZE,
                                     FR_ARTVG_SIZE, MPP_FMT_BGR_888);
        if (!output->buf)
            goto fail;
        output->bytes = (size_t)output->buf->stride[0] * FR_ARTVG_SIZE;
        output->map = mmap(NULL, output->bytes, PROT_READ | PROT_WRITE,
                           MAP_SHARED, output->buf->fd[0], 0);
        if (output->map == MAP_FAILED) {
            output->map = NULL;
            goto fail;
        }
    }
    return 0;
fail:
    fr_artvg_destroy();
    return -1;
}

void fr_artvg_destroy(void)
{
    int index;

    for (index = 0; index < 2; ++index)
        if (g_artvg.source_map[index])
            munmap(g_artvg.source_map[index], g_artvg.source_bytes);
    for (index = 0; index < FR_ARTVG_SLOTS; ++index) {
        struct fr_artvg_output *output = &g_artvg.output[index];

        if (output->map)
            munmap(output->map, output->bytes);
        if (output->buf)
            (void)artvg_free(g_artvg.vg, output->buf);
    }
    if (g_artvg.vg)
        if (g_artvg.src)
            (void)artvg_free(g_artvg.vg, g_artvg.src);
    if (g_artvg.vg)
        (void)artvg_destroy(g_artvg.vg);
    memset(&g_artvg, 0, sizeof(g_artvg));
}

int fr_artvg_resize_nv16(int slot, const struct video_plane *planes)
{
    artvg_matrix_t matrix;
    artvg_ctrl_t ctrl = {0};
    artvg_transform_edge_t edge = {0};
    int i;

    if (!g_artvg.vg || !planes || slot < 0 || slot >= FR_ARTVG_SLOTS ||
        !planes[0].vaddr || !planes[1].vaddr ||
        planes[0].len < g_artvg.source_bytes ||
        planes[1].len < g_artvg.source_bytes)
        return -1;
    for (i = 0; i < 2; ++i) {
        if (planes[i].fd >= 0 && sync_fd(planes[i].fd, DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START) < 0)
            return -1;
        if (sync_fd(g_artvg.src->fd[i], DMA_BUF_SYNC_WRITE | DMA_BUF_SYNC_START) < 0) {
            if (planes[i].fd >= 0)
                (void)sync_fd(planes[i].fd, DMA_BUF_SYNC_READ | DMA_BUF_SYNC_END);
            return -1;
        }
        memcpy(g_artvg.source_map[i], planes[i].vaddr, g_artvg.source_bytes);
        int destination_end = sync_fd(g_artvg.src->fd[i], DMA_BUF_SYNC_WRITE | DMA_BUF_SYNC_END);
        int source_end = 0;
        if (planes[i].fd >= 0)
            source_end = sync_fd(planes[i].fd, DMA_BUF_SYNC_READ | DMA_BUF_SYNC_END);
        if (destination_end < 0 || source_end < 0)
            return -1;
    }
    artvg_matrix_identity(&matrix);
    artvg_matrix_scale((float)FR_ARTVG_SIZE / (float)g_artvg.source_width,
                       (float)FR_ARTVG_SIZE / (float)g_artvg.source_height,
                       &matrix);
    edge.pad_mode = ARTVG_PAD_MODE_EDGE_REPLICATE;
    if (artvg_affine(g_artvg.vg, g_artvg.src, g_artvg.output[slot].buf,
                     NULL, &matrix, &ctrl, &edge) != ARTVG_SUCCESS ||
        artvg_flush(g_artvg.vg) != ARTVG_SUCCESS ||
        artvg_wait_finish(g_artvg.vg) != ARTVG_SUCCESS)
        return -1;
    return 0;
}

int fr_artvg_read_bgr_nchw(int slot, float *output)
{
    struct fr_artvg_output *source;
    size_t plane = (size_t)FR_ARTVG_SIZE * FR_ARTVG_SIZE;
    int y;

    if (!g_artvg.vg || !output || slot < 0 || slot >= FR_ARTVG_SLOTS)
        return -1;
    source = &g_artvg.output[slot];
    if (sync_fd(source->buf->fd[0], DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START) < 0)
        return -1;
    for (y = 0; y < FR_ARTVG_SIZE; ++y) {
        const uint8_t *row = source->map + (size_t)y * source->buf->stride[0];
        int x;

        for (x = 0; x < FR_ARTVG_SIZE; ++x) {
            size_t offset = (size_t)y * FR_ARTVG_SIZE + x;

            /* MPP BGR_888 packed words expose R,G,B bytes on this target. */
            output[offset] = row[x * 3 + 2];
            output[plane + offset] = row[x * 3 + 1];
            output[2U * plane + offset] = row[x * 3];
        }
    }
    return sync_fd(source->buf->fd[0], DMA_BUF_SYNC_READ | DMA_BUF_SYNC_END);
}
