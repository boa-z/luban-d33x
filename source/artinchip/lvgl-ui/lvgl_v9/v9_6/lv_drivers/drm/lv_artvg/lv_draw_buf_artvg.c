/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_draw_artvg_utils.h"

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
#include "src/osal/lv_os_private.h"
#include "src/misc/lv_area_private.h"
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <stdint.h>
#include <linux/dma-buf.h>
#include "lv_draw_buf_artvg.h"
#include "src/draw/lv_draw_buf_private.h"
#include "dma_allocator.h"

#define FONT_POOL_BUCKET_MAX 8

typedef struct {
    uint32_t  size;
    uint32_t  count;
    uint32_t  free_count;
    uint8_t  *head;
    uint8_t  *start;
} lv_artvg_font_pool_bucket_t;

typedef struct {
    uint32_t  size;
    uint32_t  count;
} lv_artvg_font_pool_bucket_cfg_t;

static const lv_artvg_font_pool_bucket_cfg_t g_font_bucket_cfg[] = {
    LV_ARTVG_FONT_POOL_BUCKETS
};
#define FONT_POOL_BUCKET_NUM (sizeof(g_font_bucket_cfg) / sizeof(g_font_bucket_cfg[0]))

static struct {
    lv_artvg_font_pool_bucket_t buckets[FONT_POOL_BUCKET_MAX];
    bool      enabled;

    int       fd;
    uint32_t  phy_base;
    uint8_t  *base_addr;
    uint32_t  total_size;

    lv_mutex_t lock;
} g_artvg_font_pool;

static int g_dmabuf_dev_fd = -1;

static bool artvg_font_pool_contains(const void *buf)
{
    if(!g_artvg_font_pool.base_addr || !buf)
        return false;

    return buf >= (void *)g_artvg_font_pool.base_addr
        && buf < (void *)(g_artvg_font_pool.base_addr + g_artvg_font_pool.total_size);
}

static lv_artvg_font_pool_bucket_t * artvg_font_pool_bucket_of(const void *buf)
{
    if(!artvg_font_pool_contains(buf))
        return NULL;

    for(uint32_t i = 0; i < FONT_POOL_BUCKET_NUM; i++) {
        lv_artvg_font_pool_bucket_t *b = &g_artvg_font_pool.buckets[i];
        if(b->count > 0 && (const uint8_t *)buf >= b->start
           && (const uint8_t *)buf < b->start + (size_t)b->count * b->size)
            return b;
    }
    return NULL;
}

static int32_t lv_artvg_dmabuf_dev_open(void);

static lv_draw_buf_handlers_t g_artvg_dma_handlers;
static lv_draw_buf_handlers_t g_artvg_font_handlers;
static bool g_artvg_handlers_inited = false;

static int32_t lv_artvg_dmabuf_dev_open(void);
static void lv_artvg_dmabuf_dev_close(void);
static int32_t lv_artvg_dma_buf_alloc(size_t size, int *out_fd, uint32_t *out_phy_addr);
static void * lv_artvg_dma_buf_map(int fd, size_t size);
static int32_t lv_artvg_dma_buf_unmap(void *addr, size_t size);
static void lv_artvg_dma_buf_release_fd(int fd);

static void * artvg_dma_buf_align(void * buf, lv_color_format_t color_format);
static uint32_t artvg_dma_width_to_stride(uint32_t w, lv_color_format_t color_format);
static void artvg_dma_buf_copy(lv_draw_buf_t * dest, const lv_area_t * dest_area,
                                const lv_draw_buf_t * src, const lv_area_t * src_area);

/* Font pool with DMA-BUF */
static void * artvg_font_buf_malloc_ex(lv_draw_buf_t * draw_buf, size_t size,
                                       lv_color_format_t color_format);
static void artvg_font_buf_free(void * buf);

static bool lv_artvg_enable_font_pool(void);
static void lv_artvg_disable_font_pool(void);

static void artvg_dma_buf_sync(const lv_draw_buf_t *draw_buf, const lv_area_t *area,
                               enum dma_buf_sync_flag flag)
{
    const lv_image_header_t *header;
    lv_area_t full, rect;
    uint32_t stride, bpp, offset, end;
    uint8_t *start;

    if(!draw_buf || !draw_buf->data || !area)
        return;

    /* disp buffer is nocache type, didn't need to flush */
    if(draw_buf->dma_fd <= 0)
        return;

    header = &draw_buf->header;
    stride = header->stride;
    bpp = lv_color_format_get_size(header->cf);

    full.x1 = 0;
    full.y1 = 0;
    full.x2 = (int32_t)header->w - 1;
    full.y2 = (int32_t)header->h - 1;

    if(!lv_area_intersect(&rect, area, &full))
        return;

    if(rect.x1 == full.x1 && rect.x2 == full.x2) {
        offset = 0;
        end = stride;
    }
    else {
        offset = (uint32_t)rect.x1 * bpp;
        end = ((uint32_t)rect.x2 + 1) * bpp;
    }

    offset &= ~(LV_DRAW_CACHE_LINE_SIZE - 1);
    end = LV_MIN((end + LV_DRAW_CACHE_LINE_SIZE - 1) & ~(LV_DRAW_CACHE_LINE_SIZE - 1), stride);

    start = draw_buf->data + (uint32_t)rect.y1 * stride + offset;

    dmabuf_sync_rect(draw_buf->dma_fd, (unsigned long)start, DMA_BUF_ADDR_VIRT,
                     (int32_t)(end - offset), lv_area_get_height(&rect), (int)stride, flag);
}

static void artvg_dma_buf_flush_cache(const lv_draw_buf_t *draw_buf, const lv_area_t *area)
{
    artvg_dma_buf_sync(draw_buf, area, CACHE_FLUSH);
}

static void artvg_dma_buf_invalidate_cache(const lv_draw_buf_t *draw_buf, const lv_area_t *area)
{
    artvg_dma_buf_sync(draw_buf, area, CACHE_INVALID);
}

#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
static bool artvg_draw_buf_flushable(const lv_draw_buf_t *draw_buf)
{
    return draw_buf && !artvg_font_pool_contains(draw_buf->unaligned_data);
}
#endif

static void artvg_dma_buf_copy(lv_draw_buf_t * dest, const lv_area_t * dest_area,
                                const lv_draw_buf_t * src, const lv_area_t * src_area)
{
    LV_ASSERT_NULL(dest);
    LV_ASSERT_NULL(src);

    /* Source and dest color format must be same */
    LV_ASSERT_FORMAT_MSG(dest->header.cf == src->header.cf,
                         "Color format mismatch: %d != %d",
                         dest->header.cf, src->header.cf);

    int32_t line_width;
    if(dest_area) line_width = lv_area_get_width(dest_area);
    else line_width = dest->header.w;

    /* For indexed image, copy the palette if we are copying full image area */
    if(dest_area == NULL || src_area == NULL) {
        if(LV_COLOR_FORMAT_IS_INDEXED(dest->header.cf)) {
            lv_memcpy(dest->data, src->data,
                      LV_COLOR_INDEXED_PALETTE_SIZE(dest->header.cf) * sizeof(lv_color32_t));
        }
    }

    /* Check source and dest area have same width */
    if((src_area == NULL && line_width != src->header.w) ||
       (src_area != NULL && line_width != lv_area_get_width(src_area))) {
        LV_ASSERT_MSG(0, "Source and destination areas have different width");
        return;
    }

    uint8_t * dest_bufc;
    uint8_t * src_bufc;

    if(src_area) src_bufc = lv_draw_buf_goto_xy(src, src_area->x1, src_area->y1);
    else src_bufc = lv_draw_buf_goto_xy(src, 0, 0);

    if(dest_area) dest_bufc = lv_draw_buf_goto_xy(dest, dest_area->x1, dest_area->y1);
    else dest_bufc = lv_draw_buf_goto_xy(dest, 0, 0);

    int32_t start_y, end_y;
    if(dest_area) {
        start_y = dest_area->y1;
        end_y = dest_area->y2;
    } else {
        start_y = 0;
        end_y = dest->header.h - 1;
    }

    uint32_t dest_stride = dest->header.stride;
    uint32_t src_stride = src->header.stride;
    uint32_t line_bytes = (line_width * lv_color_format_get_bpp(dest->header.cf) + 7) >> 3;

    for(; start_y <= end_y; start_y++) {
        lv_memcpy(dest_bufc, src_bufc, line_bytes);
        dest_bufc += dest_stride;
        src_bufc += src_stride;
    }

#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
    if(artvg_draw_buf_flushable(dest))
        lv_draw_buf_flush_cache(dest, dest_area);
#endif
}

#define LV_ARTVG_DMA_THRESHOLD (4 * 1024)

static void * artvg_dma_buf_malloc_ex(lv_draw_buf_t * draw_buf, size_t size,
                                      lv_color_format_t color_format)
{
    LV_UNUSED(color_format);
    if(size >= LV_ARTVG_DMA_THRESHOLD) {
        uint32_t alloc_size = (size + 4095) & ~4095;
        int fd;
        uint32_t phy_addr;
        if(lv_artvg_dma_buf_alloc(alloc_size, &fd, &phy_addr) == 0 && fd > 0) {
            void *addr = lv_artvg_dma_buf_map(fd, alloc_size);
            if(addr) {
                draw_buf->dma_fd = fd;
                draw_buf->dma_phy_addr = phy_addr;
                dmabuf_sync_range(fd, addr, (int)alloc_size, CACHE_FLUSH);
                return addr;
            }
            lv_artvg_dma_buf_release_fd(fd);
        }
    }
    size += LV_DRAW_BUF_ALIGN - 1;
    return lv_malloc(size);
}

static void artvg_dma_init(lv_draw_buf_t *draw_buf)
{
    if(draw_buf->dma_fd > 0)
        draw_buf->header.flags |= LV_IMAGE_FLAGS_USER7;
}

static void artvg_dma_deinit(lv_draw_buf_t *draw_buf)
{
    if(!lv_draw_buf_has_flag(draw_buf, LV_IMAGE_FLAGS_USER7))
        return;
    dmabuf_munmap(draw_buf->unaligned_data, draw_buf->data_size);
    lv_artvg_dma_buf_release_fd(draw_buf->dma_fd);
    draw_buf->unaligned_data = NULL;
}

static void artvg_dma_buf_free(void *buf)
{
    if(buf) lv_free(buf);
}

static void artvg_font_init(lv_draw_buf_t *draw_buf)
{
    if(draw_buf->dma_fd > 0 && !artvg_font_pool_contains(draw_buf->unaligned_data))
        draw_buf->header.flags |= LV_IMAGE_FLAGS_USER7;
}

void lv_draw_buf_artvg_init_handlers(void)
{
    if(g_artvg_handlers_inited)
        return;

    if(lv_artvg_dmabuf_dev_open() != 0) {
        LV_LOG_ERROR("Failed to open DMA-BUF device");
        return;
    }

    lv_draw_buf_init_with_default_handlers(&g_artvg_dma_handlers);

    g_artvg_dma_handlers.buf_malloc_ex_cb   = artvg_dma_buf_malloc_ex;
    g_artvg_dma_handlers.buf_free_cb        = artvg_dma_buf_free;
    g_artvg_dma_handlers.buf_init_cb        = artvg_dma_init;
    g_artvg_dma_handlers.buf_deinit_cb      = artvg_dma_deinit;
    g_artvg_dma_handlers.buf_copy_cb        = artvg_dma_buf_copy;
    g_artvg_dma_handlers.align_pointer_cb   = artvg_dma_buf_align;
    g_artvg_dma_handlers.flush_cache_cb     = artvg_dma_buf_flush_cache;
    g_artvg_dma_handlers.invalidate_cache_cb = artvg_dma_buf_invalidate_cache;
    g_artvg_dma_handlers.width_to_stride_cb = artvg_dma_width_to_stride;

    lv_draw_buf_handlers_t *default_handlers = lv_draw_buf_get_handlers();
    *default_handlers = g_artvg_dma_handlers;

    lv_draw_buf_handlers_t *font_handlers = lv_draw_buf_get_font_handlers();
    g_artvg_font_handlers = g_artvg_dma_handlers;
    g_artvg_font_handlers.buf_malloc_ex_cb = artvg_font_buf_malloc_ex;
    g_artvg_font_handlers.buf_free_cb      = artvg_font_buf_free;
    g_artvg_font_handlers.buf_init_cb      = artvg_font_init;
    g_artvg_font_handlers.buf_deinit_cb    = artvg_dma_deinit;
    *font_handlers = g_artvg_font_handlers;

#if LV_USE_DRAW_ARTVG_FONT_BUF_HANDLER
    lv_artvg_enable_font_pool();
#endif
    g_artvg_handlers_inited = true;

    LV_LOG_INFO("ArtVG DMA buffer handlers initialized");
}

void lv_draw_buf_artvg_deinit_handlers(void)
{
    if(!g_artvg_handlers_inited)
        return;

#if LV_USE_DRAW_ARTVG_FONT_BUF_HANDLER
    lv_artvg_disable_font_pool();
#endif

    lv_artvg_dmabuf_dev_close();

    g_artvg_handlers_inited = false;

    LV_LOG_INFO("ArtVG DMA buffer handlers deinitialized");
}

static int32_t lv_artvg_dmabuf_dev_open(void)
{
    if(g_dmabuf_dev_fd >= 0)
        return 0;

    g_dmabuf_dev_fd = dmabuf_device_open();
    if(g_dmabuf_dev_fd < 0) {
        LV_LOG_ERROR("Failed to open DMA-BUF device");
        return -1;
    }

    return 0;
}

static void lv_artvg_dmabuf_dev_close(void)
{
    if(g_dmabuf_dev_fd >= 0) {
        dmabuf_device_close(g_dmabuf_dev_fd);
        g_dmabuf_dev_fd = -1;
    }
}

static int32_t lv_artvg_dma_buf_alloc(size_t size, int *out_fd, uint32_t *out_phy_addr)
{
    if(g_dmabuf_dev_fd < 0) {
        if(lv_artvg_dmabuf_dev_open() != 0)
            return -1;
    }

    int fd = dmabuf_alloc(g_dmabuf_dev_fd, size);
    if(fd < 0) {
        LV_LOG_ERROR("DMA-BUF allocation failed");
        return -1;
    }

    unsigned int phy_addr = 0;
    if(ioctl(fd, DMA_BUF_IOCTL_GET_PHY_ADDR, &phy_addr) < 0) {
        LV_LOG_ERROR("Failed to get physical address: %d, fd=%d", errno, fd);
        dmabuf_free(fd);
        return -1;
    }

    *out_fd = fd;
    *out_phy_addr = phy_addr;
    return 0;
}

static void * lv_artvg_dma_buf_map(int fd, size_t size)
{
    void *addr = dmabuf_mmap(fd, size);
    if(!addr) {
        LV_LOG_ERROR("DMA buffer mmap failed: fd=%d", fd);
        return NULL;
    }
    return addr;
}

static int32_t lv_artvg_dma_buf_unmap(void *addr, size_t size)
{
    if(!addr)
        return -1;

    dmabuf_munmap(addr, size);
    return 0;
}

static void lv_artvg_dma_buf_release_fd(int fd)
{
    if(fd >= 0)
        dmabuf_free(fd);
}

/* Font buffers are written by the CPU and only read by the GPU: the glyph data
 * is pushed to DRAM after the write, no invalidation needed here. */
static void * artvg_font_buf_malloc_ex(lv_draw_buf_t * draw_buf, size_t size,
                                       lv_color_format_t color_format)
{
    LV_UNUSED(color_format);
    if(g_artvg_font_pool.enabled) {
        lv_mutex_lock(&g_artvg_font_pool.lock);
        for(uint32_t i = 0; i < FONT_POOL_BUCKET_NUM; i++) {
            lv_artvg_font_pool_bucket_t *b = &g_artvg_font_pool.buckets[i];
            if(b->count == 0 || b->free_count == 0 || size > b->size)
                continue;
            uint8_t *blk = b->head;
            b->head = *(void **)blk;
            b->free_count--;
            draw_buf->dma_fd = g_artvg_font_pool.fd;
            draw_buf->dma_phy_addr = g_artvg_font_pool.phy_base
                                     + (uint32_t)(blk - (uint8_t *)g_artvg_font_pool.base_addr);
            lv_mutex_unlock(&g_artvg_font_pool.lock);
            return blk;
        }
        lv_mutex_unlock(&g_artvg_font_pool.lock);
    }

    /* DMA fallback for oversized glyphs: allocate standalone DMA-BUF */
    {
        uint32_t alloc_size = (size + 4095) & ~4095;
        int fd;
        uint32_t phy_addr;
        if(lv_artvg_dma_buf_alloc(alloc_size, &fd, &phy_addr) == 0 && fd > 0) {
            void *addr = lv_artvg_dma_buf_map(fd, alloc_size);
            if(addr) {
                draw_buf->dma_fd = fd;
                draw_buf->dma_phy_addr = phy_addr;
                return addr;
            }
            lv_artvg_dma_buf_release_fd(fd);
        }
    }

    size += LV_DRAW_BUF_ALIGN - 1;
    return lv_malloc(size);
}

static void artvg_font_buf_free(void * buf)
{
    if(!buf) return;

    lv_artvg_font_pool_bucket_t *b = artvg_font_pool_bucket_of(buf);
    if(b) {
        lv_mutex_lock(&g_artvg_font_pool.lock);
        if((((uint8_t *)buf - b->start) % b->size) == 0) {
            *(void **)buf = b->head;
            b->head = buf;
            b->free_count++;
            lv_mutex_unlock(&g_artvg_font_pool.lock);
            return;
        }
        lv_mutex_unlock(&g_artvg_font_pool.lock);
        LV_LOG_WARN("font pool free: buf=%p not aligned to bucket %u", buf, b->size);
        return;
    }
    lv_free(buf);
}

static bool lv_artvg_enable_font_pool(void)
{
    if(g_artvg_font_pool.enabled) {
        LV_LOG_WARN("Font pool already enabled");
        return false;
    }

    uint32_t total_size = 0;
    for(uint32_t i = 0; i < FONT_POOL_BUCKET_NUM; i++)
        total_size += g_font_bucket_cfg[i].size * g_font_bucket_cfg[i].count;
    if(total_size == 0 || FONT_POOL_BUCKET_NUM > FONT_POOL_BUCKET_MAX) {
        LV_LOG_ERROR("Invalid pool parameters");
        return false;
    }

    lv_mutex_init(&g_artvg_font_pool.lock);

    int fd;
    uint32_t phy_base;

    if(lv_artvg_dma_buf_alloc(total_size, &fd, &phy_base) != 0 || fd < 0) {
        LV_LOG_ERROR("Failed to allocate font pool DMA-BUF");
        return false;
    }

    uint8_t *base_addr = lv_artvg_dma_buf_map(fd, total_size);
    if(!base_addr) {
        LV_LOG_ERROR("Failed to map font pool DMA-BUF");
        lv_artvg_dma_buf_release_fd(fd);
        return false;
    }

    uint8_t *p = base_addr;
    for(uint32_t i = 0; i < FONT_POOL_BUCKET_NUM; i++) {
        lv_artvg_font_pool_bucket_t *b = &g_artvg_font_pool.buckets[i];
        b->size = 0;
        b->count = 0;
        b->free_count = 0;
        b->start = p;
        b->head = NULL;
        if(g_font_bucket_cfg[i].count == 0)
            continue;
        if(g_font_bucket_cfg[i].size % LV_DRAW_BUF_ALIGN != 0) {
            LV_LOG_ERROR("Font pool bucket %u size %u not aligned to %d, skipped",
                         i, g_font_bucket_cfg[i].size, LV_DRAW_BUF_ALIGN);
            continue;
        }
        b->size = g_font_bucket_cfg[i].size;
        b->count = g_font_bucket_cfg[i].count;
        b->free_count = g_font_bucket_cfg[i].count;
        for(uint32_t k = g_font_bucket_cfg[i].count; k > 0; k--) {
            uint8_t *blk = p + (k - 1) * g_font_bucket_cfg[i].size;
            *(void **)blk = b->head;
            b->head = blk;
        }
        p += g_font_bucket_cfg[i].size * g_font_bucket_cfg[i].count;
    }

    g_artvg_font_pool.enabled    = true;
    g_artvg_font_pool.fd         = fd;
    g_artvg_font_pool.phy_base   = phy_base;
    g_artvg_font_pool.base_addr  = base_addr;
    g_artvg_font_pool.total_size = p - base_addr;

    return true;
}

static void lv_artvg_disable_font_pool(void)
{
    if(!g_artvg_font_pool.enabled)
        return;

    lv_mutex_lock(&g_artvg_font_pool.lock);

    bool busy = false;
    for(uint32_t i = 0; i < FONT_POOL_BUCKET_NUM; i++) {
        lv_artvg_font_pool_bucket_t *b = &g_artvg_font_pool.buckets[i];
        if(b->free_count != b->count) {
            busy = true;
            LV_LOG_WARN("Font pool bucket %u still has %u blocks in use",
                        i, b->count - b->free_count);
        }
    }

    if(busy) {
        g_artvg_font_pool.enabled = false;
        lv_mutex_unlock(&g_artvg_font_pool.lock);
        LV_LOG_WARN("Font pool in use, memory retained until process exit");
        return;
    }

    lv_artvg_dma_buf_unmap(g_artvg_font_pool.base_addr, g_artvg_font_pool.total_size);
    lv_artvg_dma_buf_release_fd(g_artvg_font_pool.fd);

    g_artvg_font_pool.enabled    = false;
    g_artvg_font_pool.fd         = -1;
    g_artvg_font_pool.phy_base   = 0;
    g_artvg_font_pool.base_addr  = NULL;
    g_artvg_font_pool.total_size = 0;

    lv_mutex_unlock(&g_artvg_font_pool.lock);
    lv_mutex_delete(&g_artvg_font_pool.lock);

    LV_LOG_INFO("Font pool disabled");
}

static uint32_t artvg_dma_width_to_stride(uint32_t w, lv_color_format_t color_format)
{
    uint32_t width_byte;
    width_byte = w * lv_color_format_get_bpp(color_format);
    width_byte = (width_byte + 7) >> 3;

    return LV_ROUND_UP(width_byte, LV_DRAW_BUF_STRIDE_ALIGN);
}

static void * artvg_dma_buf_align(void * buf, lv_color_format_t color_format)
{
    LV_UNUSED(color_format);

    uint8_t * buf_u8 = (uint8_t *)buf;
    if(buf_u8) {
        buf_u8 = (uint8_t *)LV_ROUND_UP((lv_uintptr_t)buf_u8, LV_DRAW_BUF_ALIGN);
    }
    return buf_u8;
}

#endif /* LV_USE_DRAW_ARTVG_BUF_HANDLER */
