/*
 * Copyright (C) 2025-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

/*********************
 *      INCLUDES
 *********************/

#include "lvgl.h"
#include "lv_port_disp.h"

#include "lv_draw_artvg.h"
#include "lv_draw_buf_artvg.h"
#include "lv_mpp_dec.h"
#include "dma_allocator.h"

#include "src/display/lv_display_private.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/dma-buf.h>
#include <video/mpp_types.h>

#include "mpp_disp.h"

/*********************
 *      DEFINES
 *********************/
#if LV_COLOR_DEPTH == 32
    #define DRM_FOURCC DRM_FORMAT_ARGB8888
#elif LV_COLOR_DEPTH == 24
    #define DRM_FOURCC DRM_FORMAT_RGB888
#elif LV_COLOR_DEPTH == 16
    #define DRM_FOURCC DRM_FORMAT_RGB565
#else
    #error LV_COLOR_DEPTH not supported
#endif

/**********************
 *  STATIC PROTOTYPES
 **********************/
static int drm_open(const char *path);
static int drm_allocate_dumb(drm_dev_t *drm_dev, drm_buffer_t *buf);
static int drm_allocate_dumb_sized(drm_dev_t *drm_dev, drm_buffer_t *buf,
                                   uint32_t w, uint32_t h, size_t min_bytes);
static int drm_setup_buffers(drm_dev_t *drm_dev);
static int get_display_info(drm_dev_t *drm_dev);
static enum mpp_pixel_format drm_fourcc_to_mpp_format(uint32_t fourcc);
static void fill_mpp_buf_from_drm_buf(struct mpp_buf *mb, drm_buffer_t *db,
                                       drm_dev_t *drm_dev);

#ifndef LVGL_MULTI_DISPLAY
static int heap_allocate_buf(drm_buffer_t *buf, size_t size, uint32_t pitch);
static int lv_create_draw_buf(aic_disp_t *aic);
static void disp_do_blit(aic_disp_t *aic, lv_display_t *disp,
                         lv_draw_buf_t *disp_buf);
static void disp_rotation_changed_cb(lv_event_t *e);
static void drm_flush_scanout(aic_disp_t *aic, drm_dev_t *drm_dev, int idx);
static void drm_wait_flip_done(aic_disp_t *aic);
static inline void wait_sync_ready(aic_disp_t *aic);
static void drm_flush_wait(lv_display_t *disp);
static void drm_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);
static void aic_display_thread(void *ptr);
#else
static void multi_wait_flip(void);
static void multi_drm_flush_wait(lv_display_t *disp);
static void multi_drm_flush(lv_display_t *disp, const lv_area_t *area,
                            uint8_t *px_map);
static void multi_drm_flush_scanout(aic_disp_t *aic, drm_dev_t *drm_dev,
                                    int idx);
static lv_display_t *multi_display_create(uint8_t slot);
static void multi_display_init(void);
#endif

/**********************
 *  STATIC VARIABLES
 **********************/
/* mpp buffer descriptors, one per DRM scanout buffer, filled once at
 * buffer setup. mpp_disp copies the descriptor synchronously on configure,
 * file scope keeps them stable for the lifetime of the display. */
static struct mpp_buf disp_mpp_bufs[2];

/**********************
 *      MACROS
 **********************/
#ifndef DIV_ROUND_UP
    #define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#endif

#define NS_PER_SEC      1000000000

/**********************
 *   GLOBAL FUNCTIONS
 **********************/
#if defined(LV_ROTATE_DEGREE) && (LV_ROTATE_DEGREE % 90 != 0)
#error "LV_ROTATE_DEGREE must be a multiple of 90"
#endif

#if defined(LV_DISPLAY_ROTATE_EN) && !defined(LV_ROTATE_DEGREE)
#warning "LV_DISPLAY_ROTATE_EN without LV_ROTATE_DEGREE: starts at 0 degrees, runtime lv_display_set_rotation() still works"
#elif defined(LV_ROTATE_DEGREE) && !defined(LV_DISPLAY_ROTATE_EN)
#warning "LV_ROTATE_DEGREE without LV_DISPLAY_ROTATE_EN: rotation disabled"
#endif

#if DISP_SHOW_FPS == 1
static double get_time_gap(struct timespec *start, struct timespec *end)
{
    double diff;

    if (end->tv_nsec < start->tv_nsec) {
        diff = (double)(NS_PER_SEC + end->tv_nsec - start->tv_nsec) / NS_PER_SEC;
        diff += end->tv_sec - 1 - start->tv_sec;
    } else {
        diff = (double)(end->tv_nsec - start->tv_nsec) / NS_PER_SEC;
        diff += end->tv_sec - start->tv_sec;
    }

    return diff;
}

static int cal_fps(double gap, int cnt)
{
    return (int)(cnt / gap);
}
#endif

static void display_cal_frame_rate(aic_disp_t *aic_disp)
{
#if DISP_SHOW_FPS == 1
    static int start_cal = 0;
    static int frame_cnt = 0;
    static struct timespec start, end;
    double interval = 0.5;
    double gap = 0;

    if (start_cal == 0) {
        start_cal = 1;
        clock_gettime(CLOCK_MONOTONIC, &start);
    }

    clock_gettime(CLOCK_MONOTONIC, &end);
    gap = get_time_gap(&start, &end);
    if (gap >= interval) {
        aic_disp->fps = cal_fps(gap, frame_cnt);
        frame_cnt = 0;
        start_cal = 0;
    } else {
        frame_cnt++;
    }
#else
    (void)aic_disp;
#endif
}

static lv_color_format_t lv_display_fmt(int drm_fourcc)
{
    lv_color_format_t fmt = LV_COLOR_FORMAT_ARGB8888;
    switch(drm_fourcc) {
    case DRM_FORMAT_ARGB8888:
        fmt = LV_COLOR_FORMAT_ARGB8888;
        break;
    case DRM_FORMAT_RGB888:
        fmt = LV_COLOR_FORMAT_RGB888;
        break;
    case DRM_FORMAT_RGB565:
        fmt = LV_COLOR_FORMAT_RGB565;
        break;
    default:
        LV_LOG_ERROR("unsupported pixel bits:%d", drm_fourcc);
        break;
    }
    return fmt;
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

static enum mpp_pixel_format drm_fourcc_to_mpp_format(uint32_t fourcc)
{
    switch (fourcc) {
    case DRM_FORMAT_ARGB8888:
        return MPP_FMT_ARGB_8888;
    case DRM_FORMAT_RGB888:
        return MPP_FMT_RGB_888;
    case DRM_FORMAT_RGB565:
        return MPP_FMT_RGB_565;
    default:
        LV_LOG_ERROR("unsupported DRM fourcc: 0x%x", fourcc);
        return MPP_FMT_ARGB_8888;
    }
}

static void fill_mpp_buf_from_drm_buf(struct mpp_buf *mb, drm_buffer_t *db,
                                       drm_dev_t *drm_dev)
{
    memset(mb, 0, sizeof(*mb));
    mb->buf_type    = MPP_DMA_BUF_FD;
    mb->fd[0]       = db->fd;
    mb->phy_addr[0] = db->phy_addr;
    mb->stride[0]   = db->pitch;
    mb->size.width  = (int)drm_dev->width;
    mb->size.height = (int)drm_dev->height;
    mb->format      = drm_fourcc_to_mpp_format(drm_dev->fourcc);
}

static int drm_open(const char *path)
{
    int fd, flags;
    uint64_t has_dumb;
    int ret;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        LV_LOG_ERROR("cannot open \"%s\"", path);
        return -1;
    }

    /* set FD_CLOEXEC flag */
    if ((flags = fcntl(fd, F_GETFD)) < 0 ||
       fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
        LV_LOG_ERROR("fcntl FD_CLOEXEC failed");
        goto err;
    }

    /* check capability */
    ret = drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &has_dumb);
    if (ret < 0 || has_dumb == 0) {
        LV_LOG_ERROR("drmGetCap DRM_CAP_DUMB_BUFFER failed or \"%s\" doesn't have dumb buffer",
                     path);
        goto err;
    }

    return fd;
err:
    close(fd);
    return -1;
}

static void drm_free_dumb(drm_dev_t *drm_dev, drm_buffer_t *buf)
{
    if (buf->map && buf->map != MAP_FAILED)
        munmap(buf->map, buf->size);

    if (buf->fd >= 0)
        close(buf->fd);

    if (buf->id)
        drmModeRmFB(drm_dev->fd, buf->id);

    if (buf->handle) {
        struct drm_mode_destroy_dumb dreq = { .handle = buf->handle };
        drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
    }

    lv_memzero(buf, sizeof(*buf));
    buf->fd = -1;
}

static int drm_allocate_dumb(drm_dev_t *drm_dev, drm_buffer_t *buf)
{
    return drm_allocate_dumb_sized(drm_dev, buf, drm_dev->width, drm_dev->height, 0);
}

static int drm_allocate_dumb_sized(drm_dev_t *drm_dev, drm_buffer_t *buf,
                                   uint32_t w, uint32_t h, size_t min_bytes)
{
    struct drm_mode_create_dumb creq;
    struct drm_mode_map_dumb mreq;
    uint32_t handles[4] = {0}, pitches[4] = {0}, offsets[4] = {0};
    int ret;

    buf->map = NULL;
    buf->fd = -1;

    /* create dumb buffer */
    lv_memzero(&creq, sizeof(creq));
    creq.width = w;
    creq.height = h;
    creq.bpp = LV_COLOR_DEPTH;
    ret = drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq);
    if (ret < 0) {
        LV_LOG_ERROR("DRM_IOCTL_MODE_CREATE_DUMB fail");
        goto err;
    }

    if (min_bytes && min_bytes > creq.size) {
        uint32_t height = DIV_ROUND_UP(min_bytes, creq.pitch);
        drmModeDestroyDumbBuffer(drm_dev->fd, creq.handle);
        return drm_allocate_dumb_sized(drm_dev, buf, w, height, 0);
    }

    buf->handle = creq.handle;
    buf->pitch = creq.pitch;
    buf->size = creq.size;

    /* prepare buffer for memory mapping */
    lv_memzero(&mreq, sizeof(mreq));
    mreq.handle = creq.handle;
    ret = drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq);
    if (ret) {
        LV_LOG_ERROR("DRM_IOCTL_MODE_MAP_DUMB fail");
        goto err;
    }

    buf->offset = mreq.offset;
    LV_LOG_TRACE("dump buf size %lu pitch %u offset %u",
            buf->size, buf->pitch, buf->offset);

    /* perform actual memory mapping */
    buf->map = mmap(0, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_dev->fd, mreq.offset);
    if (buf->map == MAP_FAILED) {
        LV_LOG_ERROR("mmap fail");
        goto err;
    }

    /* create framebuffer object for the dumb-buffer */
    handles[0] = creq.handle;
    pitches[0] = creq.pitch;
    offsets[0] = 0;
    ret = drmModeAddFB2(drm_dev->fd, w, h, drm_dev->fourcc,
                        handles, pitches, offsets, &buf->id, 0);
    if (ret) {
        LV_LOG_ERROR("drmModeAddFB fail");
        goto err;
    }

    ret = drmPrimeHandleToFD(drm_dev->fd, buf->handle, 0, &buf->fd);
    if (ret) {
        LV_LOG_ERROR("drmPrimeHandleToFD fail");
        goto err;
    }

    if (ioctl(buf->fd, DMA_BUF_IOCTL_GET_PHY_ADDR, &buf->phy_addr) < 0)
        LV_LOG_ERROR("DMA_BUF_IOCTL_GET_PHY_ADDR fail");

    return 0;

err:
    drm_free_dumb(drm_dev, buf);
    return -1;
}

#ifndef LVGL_MULTI_DISPLAY
static int heap_allocate_buf(drm_buffer_t *buf, size_t size, uint32_t pitch)
{
    static int heap_fd = -1;

    if (heap_fd < 0) {
        heap_fd = dmabuf_device_open();
        if (heap_fd < 0) {
            LV_LOG_ERROR("open mpp heap fail");
            return -1;
        }
    }

    buf->fd = dmabuf_alloc(heap_fd, (int)size);
    if (buf->fd < 0) {
        LV_LOG_ERROR("mpp heap alloc fail");
        return -1;
    }

    buf->map = dmabuf_mmap(buf->fd, (int)size);
    if (buf->map == NULL) {
        LV_LOG_ERROR("mpp heap mmap fail");
        dmabuf_free(buf->fd);
        buf->fd = -1;
        return -1;
    }

    if (ioctl(buf->fd, DMA_BUF_IOCTL_GET_PHY_ADDR, &buf->phy_addr) < 0)
        LV_LOG_ERROR("DMA_BUF_IOCTL_GET_PHY_ADDR fail");

    buf->pitch = pitch;
    buf->size = size;
    return 0;
}
#endif

static int drm_setup_buffers(drm_dev_t *drm_dev)
{
    int i, ret;

    for (i = 0; i < 2; i++) {
        ret = drm_allocate_dumb(drm_dev, &drm_dev->drm_bufs[i]);
        if (ret)
            goto err;

        fill_mpp_buf_from_drm_buf(&disp_mpp_bufs[i],
                                  &drm_dev->drm_bufs[i], drm_dev);
    }

    return 0;

err:
    while (--i >= 0)
        drm_free_dumb(drm_dev, &drm_dev->drm_bufs[i]);

    return ret;
}

static int get_display_info(drm_dev_t *drm_dev)
{
    drmModeRes *res = NULL;
    drmModeConnector *conn = NULL;
    int ret = -1;
    int i;

    res = drmModeGetResources(drm_dev->fd);
    if (!res) {
        LV_LOG_ERROR("drmModeGetResources() failed");
        return -1;
    }

    /* find first connected connector */
    for (i = 0; i < res->count_connectors; i++) {
        conn = drmModeGetConnector(drm_dev->fd, res->connectors[i]);
        if (!conn)
            continue;

        if (conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0)
            break;

        drmModeFreeConnector(conn);
        conn = NULL;
    }

    if (!conn) {
        LV_LOG_ERROR("suitable connector not found");
        goto free_res;
    }

    drm_dev->width = conn->modes[0].hdisplay;
    drm_dev->height = conn->modes[0].vdisplay;
    drm_dev->mmWidth = conn->mmWidth;
    drm_dev->mmHeight = conn->mmHeight;

    LV_LOG_INFO("Display: %dx%d (%dmm x %dmm)",
                drm_dev->width, drm_dev->height,
                drm_dev->mmWidth, drm_dev->mmHeight);

    ret = 0;

    drmModeFreeConnector(conn);
free_res:
    drmModeFreeResources(res);
    return ret;
}

static inline uint32_t drm_commit_flags(void)
{
    static bool modeset_done = false;

    if (modeset_done)
        return 0;

    modeset_done = true;

    return DRM_MODE_ATOMIC_ALLOW_MODESET;
}

#ifndef LVGL_MULTI_DISPLAY
static void drm_wait_flip_done(aic_disp_t *aic)
{
    int ret;

    if (aic->flip_fd < 0)
        return;

    do {
        ret = mpp_disp_eventfd_wait(aic->de_dev, aic->flip_fd, -1);
    } while (ret == -EINTR);

    if (ret < 0) {
        LV_LOG_ERROR("wait flip failed: %d", ret);
        return;
    }

    aic->flip_fd = -1;
}

static inline void wait_sync_ready(aic_disp_t *aic)
{
    while (aic->sync_ready == false) {
        if (aic->exit_status)
            break;

        lv_thread_sync_wait(&aic->sync_notify);
    }
}

static void aic_display_thread(void *ptr)
{
    aic_disp_t *aic = (aic_disp_t *)ptr;

    while (1) {
        while (aic->flush_act == false) {
            if (aic->exit_status)
                break;

            lv_thread_sync_wait(&aic->sync);
        }

        aic->flush_act = false;

        drm_wait_flip_done(aic);

        aic->sync_ready = true;
        lv_thread_sync_signal(&aic->sync_notify);

        if (aic->exit_status) {
            LV_LOG_INFO("Ready to exit aic display thread.");
            break;
        }
    }

    lv_thread_sync_delete(&aic->sync);
    lv_thread_sync_delete(&aic->sync_notify);
    LV_LOG_INFO("Exit aic display thread.");
}

static void drm_flush_scanout(aic_disp_t *aic, drm_dev_t *drm_dev, int idx)
{
    struct mpp_disp_layer_config config = {
        .buf = &disp_mpp_bufs[idx],
        .dst = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
        .src = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
#ifdef LV_DASHCAM_DEMO
        .zpos = 4,
        .flags = MPP_DISP_CONFIG_PIN_HW_LAYER,
        .hw_layer_id = 3,
#else
        /* stock: UI layer floats one step above the single video layer */
        .zpos = 1,
#endif
        .blend_mode = MPP_DISP_BLEND_PREMULTI,
        .alpha.enable = 1,
        .alpha.mode = 0,    /* per-pixel alpha */
        .alpha.value = 255,
    };
    int event_fd = -1;
    int ret;

    LV_PROFILER_BEGIN_TAG("drm_commit");
    mpp_disp_layer_configure(aic->de_layer, &config);
    ret = mpp_disp_commit_async(aic->de_output, drm_commit_flags(), &event_fd);
    LV_PROFILER_END_TAG("drm_commit");

    if (ret < 0) {
        LV_LOG_ERROR("mpp_disp_commit_async failed: %d", ret);
        return;
    }

    aic->flip_fd = event_fd;

    /* One commit per frame, so this is the frame boundary */

    display_cal_frame_rate(aic);
    LV_LOG_TRACE("Flush done");
}

static void disp_rotation_changed_cb(lv_event_t *e)
{
    lv_display_t *disp = lv_event_get_target(e);
    lv_color_format_t cf = lv_display_get_color_format(disp);
    int32_t w = lv_display_get_horizontal_resolution(disp);
    int32_t h = lv_display_get_vertical_resolution(disp);

    if (lv_draw_buf_reshape(&disp->_static_buf1, cf, w, h, LV_STRIDE_AUTO) == NULL ||
        (disp->_static_buf2.data && lv_draw_buf_reshape(&disp->_static_buf2, cf, w, h, LV_STRIDE_AUTO) == NULL)) {
        LV_LOG_ERROR("reshape %dx%d failed, both buffers must fit either orientation", (int)w, (int)h);
        return;
    }
}

static void disp_do_blit(aic_disp_t *aic, lv_display_t *disp,
                         lv_draw_buf_t *disp_buf)
{
    drm_dev_t *drm_dev = lv_display_get_driver_data(disp);
    void *dest_buf = drm_dev->drm_bufs[aic->buf_id].map;
    int32_t hor_res = lv_display_get_horizontal_resolution(disp);
    int32_t ver_res = lv_display_get_vertical_resolution(disp);
    lv_color_format_t cf = lv_display_get_color_format(disp);
    int32_t src_stride = (int32_t)disp_buf->header.stride;
    int32_t dst_stride = (int32_t)drm_dev->drm_bufs[0].pitch;
    lv_display_rotation_t rotation = lv_display_get_rotation(disp);
    drm_buffer_t *src = NULL;

    if (aic->draw_buf && aic->draw_buf->map == disp_buf->data)
        src = aic->draw_buf;
    else if (aic->draw_buf2 && aic->draw_buf2->map == disp_buf->data)
        src = aic->draw_buf2;

    if (src) {
        dmabuf_sync_range(src->fd, src->map, (int)src->size, CACHE_FLUSH);
    }

#if LV_USE_DRAW_ARTVG
    lv_draw_artvg_rotate(disp_buf->data, dest_buf, hor_res, ver_res,
                         src_stride, dst_stride, rotation, cf);
#else
    /* lv_draw_sw_rotate does nothing at ROTATION_0, copy row by row instead */
    if (rotation == LV_DISPLAY_ROTATION_0) {
        const uint8_t *src_data = disp_buf->data;
        uint8_t *dst = dest_buf;
        int32_t row_bytes = LV_MIN(src_stride, dst_stride);
        for (int32_t y = 0; y < ver_res; y++)
            memcpy(dst + (size_t)y * dst_stride, src_data + (size_t)y * src_stride, row_bytes);
        return;
    }
    lv_draw_sw_rotate(disp_buf->data, dest_buf, hor_res, ver_res,
                      src_stride, dst_stride, rotation, cf);
#endif
}

static void drm_flush_wait(lv_display_t *disp)
{
    aic_disp_t *aic = lv_display_get_user_data(disp);
    if (!aic->rotate_en) {

        drm_wait_flip_done(aic);
    }
}

static void drm_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (!lv_display_flush_is_last(disp)) return;

    LV_UNUSED(area);

    aic_disp_t *aic = lv_display_get_user_data(disp);
    drm_dev_t *drm_dev = lv_display_get_driver_data(disp);

    if (!aic->rotate_en) {
        for (int idx = 0; idx < 2; idx++) {
            if (drm_dev->drm_bufs[idx].map == px_map) {
                drm_flush_scanout(aic, drm_dev, idx);
                break;
            }
        }
        return;
    }

    /* The display thread owns the flip handshake while rotating */
    wait_sync_ready(aic);
    aic->sync_ready = false;

    aic->buf_id = aic->buf_id > 0 ? 0 : 1;

    disp_do_blit(aic, disp, lv_display_get_buf_active(disp));

    drm_flush_scanout(aic, drm_dev, (int)aic->buf_id);

    aic->flush_act = true;
    lv_thread_sync_signal(&aic->sync);
}

static int lv_create_draw_buf(aic_disp_t *aic)
{
    drm_dev_t *drm_dev = &aic->drm_dev;
    lv_color_format_t cf = lv_display_fmt(DRM_FOURCC);
    uint32_t w = drm_dev->width, h = drm_dev->height;
    size_t min_bytes = LV_MAX(lv_draw_buf_width_to_stride(w, cf) * (size_t)h,
                               lv_draw_buf_width_to_stride(h, cf) * (size_t)w);
    drm_buffer_t *bufs[2] = { NULL, NULL };
    int i, ret;

    for (i = 0; i < 2; i++) {
        bufs[i] = lv_malloc_zeroed(sizeof(drm_buffer_t));
        if (bufs[i] == NULL) {
            LV_LOG_ERROR("malloc drm_buffer_t buf fail");
            ret = -1;
            goto err;
        }

        ret = heap_allocate_buf(bufs[i], min_bytes,
                                lv_draw_buf_width_to_stride(w, cf));
        if (ret) {
            LV_LOG_ERROR("allocate draw buf %d fail", i);
            goto err;
        }
    }

    aic->draw_buf = bufs[0];
    aic->draw_buf2 = bufs[1];

    LV_LOG_TRACE("create draw buf size %lu", (unsigned long)bufs[0]->size);

    return 0;

err:
    for (i = 0; i < 2; i++) {
        if (bufs[i] == NULL)
            continue;
        if (bufs[i]->fd > 0)
            dmabuf_free(bufs[i]->fd);
        lv_free(bufs[i]);
    }
    return ret;
}

static int lv_linux_drm_set_file(aic_disp_t *aic, const char *file)
{
    drm_dev_t *drm_dev = &aic->drm_dev;
    int ret;

    /* 1. Open DRM device (our fd for dumb buffers) */
    ret = drm_open(file);
    if (ret < 0)
        return -1;
    drm_dev->fd = ret;

    /* 2. Create mpp_disp device (auto-detect: IPC daemon or in-process) */
    aic->de_dev = mpp_disp_device_create(NULL);
    if (!aic->de_dev) {
        LV_LOG_ERROR("mpp_disp_device_create failed");
        ret = -1;
        goto err_close_drm;
    }

    /* 3. Get display info from connector */
    ret = get_display_info(drm_dev);
    if (ret) {
        LV_LOG_ERROR("get display info failed");
        goto err_destroy_dev;
    }

    /* 4. Create output (use first CRTC) */
    aic->de_output = mpp_disp_output_create(aic->de_dev, MPP_DISP_FIRST_CRTC);
    if (!aic->de_output) {
        LV_LOG_ERROR("mpp_disp_output_create failed");
        ret = -1;
        goto err_destroy_dev;
    }

    /* 5. Create primary layer */
    aic->de_layer = mpp_disp_layer_create(aic->de_output);
    if (!aic->de_layer) {
        LV_LOG_ERROR("mpp_disp_layer_create failed");
        ret = -1;
        goto err_destroy_output;
    }

    /* 6. Allocate scanout buffers and render buffers */
    drm_dev->fourcc = DRM_FOURCC;
    ret = drm_setup_buffers(drm_dev);
    if (ret) {
        LV_LOG_ERROR("scanout buffer allocation failed");
        goto err_destroy_layer;
    }

    if (aic->rotate_en) {
        ret = lv_create_draw_buf(aic);
        if (ret) {
            LV_LOG_ERROR("create draw buffer failed");
            goto err_destroy_layer;
        }
        aic->buf_id = 0;
    }

    /* Release DRM master so mpp_disp can acquire it for modeset */
    drmDropMaster(drm_dev->fd);

    LV_LOG_TRACE("DRM subsystem and buffer mapped successfully");

    /* 7. Create LVGL display */
    int32_t hor_res = drm_dev->width;
    int32_t ver_res = drm_dev->height;
    uint32_t mmWidth = drm_dev->mmWidth;

    lv_display_t *disp = lv_display_create(hor_res, ver_res);
    if (!disp) {
        LV_LOG_ERROR("lv_display_create failed");
        ret = -1;
        goto err_destroy_layer;
    }

    lv_color_format_t cf = lv_display_fmt(DRM_FOURCC);
    lv_display_set_color_format(disp, cf);

    lv_display_set_resolution(disp, hor_res, ver_res);
    if (aic->rotate_en) {
        lv_display_set_buffers(disp, aic->draw_buf->map, aic->draw_buf2->map,
                               aic->draw_buf->size, LV_DISPLAY_RENDER_MODE_DIRECT);

        disp->_static_buf1.dma_fd = aic->draw_buf->fd;
        disp->_static_buf1.dma_phy_addr = aic->draw_buf->phy_addr;
        disp->_static_buf2.dma_fd = aic->draw_buf2->fd;
        disp->_static_buf2.dma_phy_addr = aic->draw_buf2->phy_addr;
    } else {
        /* LVGL draws straight into the scanout buffers, pan-display style */
        size_t buf_size = LV_MIN(drm_dev->drm_bufs[1].size, drm_dev->drm_bufs[0].size);
        lv_display_set_buffers(disp, drm_dev->drm_bufs[1].map, drm_dev->drm_bufs[0].map,
                               buf_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    }

    lv_display_add_event_cb(disp, disp_rotation_changed_cb, LV_EVENT_RESOLUTION_CHANGED, NULL);

    if (aic->rotate_en) {
        lv_display_set_rotation(disp, aic->rotate_degree);
        LV_LOG_INFO("Rotation: %d degrees, blit render buffer to scanout",
                    aic->rotate_degree * 90);
    }

    lv_display_set_driver_data(disp, drm_dev);
    lv_display_set_user_data(disp, aic);
    lv_display_set_flush_wait_cb(disp, drm_flush_wait);
    lv_display_set_flush_cb(disp, drm_flush);

    if (mmWidth)
        lv_display_set_dpi(disp, DIV_ROUND_UP(hor_res * 25400, mmWidth * 1000));

    LV_LOG_INFO("Display: %" LV_PRId32 "x%" LV_PRId32 " at %" LV_PRId32 " dpi",
                hor_res, ver_res, lv_display_get_dpi(disp));

    return 0;

err_destroy_layer:
    mpp_disp_layer_destroy(aic->de_layer);
    aic->de_layer = NULL;
err_destroy_output:
    mpp_disp_output_destroy(aic->de_output);
    aic->de_output = NULL;
err_destroy_dev:
    mpp_disp_device_destroy(aic->de_dev);
    aic->de_dev = NULL;
err_close_drm:
    close(drm_dev->fd);
    drm_dev->fd = -1;
    return ret;
}
#else /* LVGL_MULTI_DISPLAY */

#ifndef LVGL_DISP0_LAYER
    #define LVGL_DISP0_LAYER 2
#endif
#ifndef LVGL_DISP1_LAYER
    #define LVGL_DISP1_LAYER 0
#endif

#if LVGL_DISP0_LAYER < 0 || LVGL_DISP0_LAYER > 3 || \
    LVGL_DISP1_LAYER < 0 || LVGL_DISP1_LAYER > 3
#error "multi-display: hardware layer must be in range 0..3"
#endif
#if LVGL_DISP0_LAYER == LVGL_DISP1_LAYER
#error "multi-display: the two displays must use different hardware layers"
#endif

#define MULTI_DISP_NUM 2

/* DE layer pinned by each display. Slot 0 is created first and becomes
 * the LVGL default display, which is where the UI is drawn; the second
 * one is the background. */
static const uint8_t multi_slot_layer[MULTI_DISP_NUM] = {
    LVGL_DISP0_LAYER,
    LVGL_DISP1_LAYER,
};

typedef struct {
    int drm_fd;
    struct mpp_disp_device *de_dev;
    struct mpp_disp_output *de_output;
    uint32_t width;
    uint32_t height;
    uint32_t mm_width;
    uint32_t mm_height;
    /* mpp_disp allows one async commit in flight per device */
    int flip_fd;
} multi_disp_ctx_t;

static multi_disp_ctx_t multi_ctx = {
    .drm_fd = -1,
    .flip_fd = -1,
};

static void multi_wait_flip(void)
{
    int ret;

    if (multi_ctx.flip_fd < 0)
        return;

    do {
        ret = mpp_disp_eventfd_wait(multi_ctx.de_dev, multi_ctx.flip_fd, -1);
    } while (ret == -EINTR);

    if (ret < 0)
        LV_LOG_ERROR("multi-display: wait flip failed: %d", ret);

    multi_ctx.flip_fd = -1;
}

static int multi_ctx_init(void)
{
    drm_dev_t probe = {0};
    int ret;

    if (multi_ctx.de_dev)
        return 0;

    ret = drm_open("/dev/dri/card0");
    if (ret < 0)
        return -1;
    multi_ctx.drm_fd = ret;

    probe.fd = multi_ctx.drm_fd;
    if (get_display_info(&probe)) {
        LV_LOG_ERROR("multi-display: get display info failed");
        goto err_close;
    }
    multi_ctx.width = probe.width;
    multi_ctx.height = probe.height;
    multi_ctx.mm_width = probe.mmWidth;
    multi_ctx.mm_height = probe.mmHeight;

    multi_ctx.de_dev = mpp_disp_device_create(NULL);
    if (!multi_ctx.de_dev) {
        LV_LOG_ERROR("multi-display: mpp_disp_device_create failed");
        goto err_close;
    }

    multi_ctx.de_output = mpp_disp_output_create(multi_ctx.de_dev,
                                                 MPP_DISP_FIRST_CRTC);
    if (!multi_ctx.de_output) {
        LV_LOG_ERROR("multi-display: mpp_disp_output_create failed");
        goto err_device;
    }

    /* Release DRM master so mpp_disp can acquire it for modeset */
    drmDropMaster(multi_ctx.drm_fd);

    return 0;

err_device:
    mpp_disp_device_destroy(multi_ctx.de_dev);
    multi_ctx.de_dev = NULL;
err_close:
    close(multi_ctx.drm_fd);
    multi_ctx.drm_fd = -1;
    return -1;
}

static void multi_drm_flush_scanout(aic_disp_t *aic, drm_dev_t *drm_dev,
                                    int idx)
{
    uint8_t slot = aic->multi_slot;
    struct mpp_disp_layer_config config = {
        .buf = &aic->mpp_bufs[idx],
        .dst = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
        .src = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
        .zpos = 1,
        .flags = MPP_DISP_CONFIG_PIN_HW_LAYER,
        .hw_layer_id = multi_slot_layer[slot],
        .blend_mode = MPP_DISP_BLEND_PREMULTI,
        .alpha.enable = 1,
        .alpha.mode = 0,    /* per-pixel alpha */
        .alpha.value = 255,
    };
    int event_fd = -1;
    int ret;

    multi_wait_flip();

    LV_PROFILER_BEGIN_TAG("drm_commit");
    mpp_disp_layer_configure(aic->de_layer, &config);
    ret = mpp_disp_commit_async(aic->de_output, drm_commit_flags(), &event_fd);
    LV_PROFILER_END_TAG("drm_commit");

    if (ret < 0) {
        LV_LOG_ERROR("multi-display: commit failed: %d", ret);
        return;
    }

    multi_ctx.flip_fd = event_fd;
    display_cal_frame_rate(aic);
}

static void multi_drm_flush_wait(lv_display_t *disp)
{
    LV_UNUSED(disp);
    multi_wait_flip();
}

static void multi_drm_flush(lv_display_t *disp, const lv_area_t *area,
                            uint8_t *px_map)
{
    aic_disp_t *aic;
    drm_dev_t *drm_dev;
    int idx;

    if (!lv_display_flush_is_last(disp))
        return;

    LV_UNUSED(area);

    aic = lv_display_get_user_data(disp);
    drm_dev = lv_display_get_driver_data(disp);

    for (idx = 0; idx < 2; idx++) {
        if (drm_dev->drm_bufs[idx].map == px_map)
            break;
    }

    if (idx >= 2)
        return;

    multi_drm_flush_scanout(aic, drm_dev, idx);
}

static lv_display_t *multi_display_create(uint8_t slot)
{
    aic_disp_t *aic;
    drm_dev_t *drm_dev;
    lv_display_t *disp;
    lv_color_format_t cf;
    int32_t hor_res;
    int32_t ver_res;
    size_t buf_size;

    if (slot >= MULTI_DISP_NUM)
        return NULL;

    aic = lv_malloc_zeroed(sizeof(aic_disp_t));
    LV_ASSERT_MALLOC(aic);
    if (!aic)
        return NULL;

    aic->flip_fd = -1;
    aic->multi_slot = slot;
    aic->mpp_bufs = lv_malloc_zeroed(2 * sizeof(struct mpp_buf));
    LV_ASSERT_MALLOC(aic->mpp_bufs);
    if (!aic->mpp_bufs) {
        lv_free(aic);
        return NULL;
    }

    drm_dev = &aic->drm_dev;
    drm_dev->fd = multi_ctx.drm_fd;
    drm_dev->width = multi_ctx.width;
    drm_dev->height = multi_ctx.height;
    drm_dev->mmWidth = multi_ctx.mm_width;
    drm_dev->mmHeight = multi_ctx.mm_height;
    drm_dev->fourcc = DRM_FOURCC;

    aic->de_dev = multi_ctx.de_dev;
    aic->de_output = multi_ctx.de_output;
    aic->de_layer = mpp_disp_layer_create(multi_ctx.de_output);
    if (!aic->de_layer) {
        LV_LOG_ERROR("multi-display: layer create failed");
        goto err_free;
    }

    if (drm_setup_buffers(drm_dev)) {
        LV_LOG_ERROR("multi-display: scanout buffer allocation failed");
        goto err_layer;
    }
    memcpy(aic->mpp_bufs, disp_mpp_bufs, sizeof(disp_mpp_bufs));

    hor_res = (int32_t)drm_dev->width;
    ver_res = (int32_t)drm_dev->height;
    cf = lv_display_fmt(DRM_FOURCC);

    disp = lv_display_create(hor_res, ver_res);
    if (!disp) {
        LV_LOG_ERROR("multi-display: lv_display_create failed");
        goto err_buffers;
    }

    lv_display_set_color_format(disp, cf);
    lv_display_set_resolution(disp, hor_res, ver_res);

    /* LVGL draws straight into the scanout buffers, pan-display style */
    buf_size = LV_MIN(drm_dev->drm_bufs[1].size, drm_dev->drm_bufs[0].size);
    lv_display_set_buffers(disp, drm_dev->drm_bufs[1].map,
                           drm_dev->drm_bufs[0].map, buf_size,
                           LV_DISPLAY_RENDER_MODE_DIRECT);

    lv_display_set_driver_data(disp, drm_dev);
    lv_display_set_user_data(disp, aic);
    lv_display_set_flush_wait_cb(disp, multi_drm_flush_wait);
    lv_display_set_flush_cb(disp, multi_drm_flush);

    if (multi_ctx.mm_width)
        lv_display_set_dpi(disp, DIV_ROUND_UP(hor_res * 25400,
                                              multi_ctx.mm_width * 1000));

    LV_LOG_INFO("multi-display slot%u: L%u, %" LV_PRId32 "x%" LV_PRId32,
                (unsigned)slot, (unsigned)multi_slot_layer[slot],
                hor_res, ver_res);

    return disp;

err_buffers:
    drm_free_dumb(drm_dev, &drm_dev->drm_bufs[1]);
    drm_free_dumb(drm_dev, &drm_dev->drm_bufs[0]);
err_layer:
    mpp_disp_layer_destroy(aic->de_layer);
    aic->de_layer = NULL;
err_free:
    lv_free(aic->mpp_bufs);
    lv_free(aic);
    return NULL;
}

static void multi_display_init(void)
{
    static bool inited;

    if (inited)
        return;
    inited = true;

#if LV_USE_MPP_DEC
    lv_mpp_dec_init();
#endif

#if LV_USE_DRAW_ARTVG
    lv_draw_artvg_init();
#elif LV_USE_DRAW_BUF_DMA
    lv_draw_buf_artvg_init_handlers();
#endif

#if LV_USE_PROFILER
    my_profiler_init();
#endif

#if defined(LV_DISPLAY_ROTATE_EN)
    LV_LOG_WARN("multi-display: rotation is not supported, disabled");
#endif

    if (multi_ctx_init())
        return;

    if (!multi_display_create(0) || !multi_display_create(1)) {
        LV_LOG_ERROR("multi-display: display creation failed");
        return;
    }

    LV_LOG_USER("multi-display: slot0 L%u, slot1 L%u",
                (unsigned)multi_slot_layer[0],
                (unsigned)multi_slot_layer[1]);
}
#endif /* LVGL_MULTI_DISPLAY */

void lv_port_disp_init(void)
{
#ifdef LVGL_MULTI_DISPLAY
    multi_display_init();
#else
#if LV_USE_MPP_DEC
    lv_mpp_dec_init();
#endif

#if LV_USE_DRAW_ARTVG
    lv_draw_artvg_init();
#elif LV_USE_DRAW_BUF_DMA
    lv_draw_buf_artvg_init_handlers();
#endif

    aic_disp_t *aic = lv_malloc_zeroed(sizeof(aic_disp_t));
    LV_ASSERT_MALLOC(aic);
    if (!aic)
        return;

    aic->flip_fd = -1;

#if defined(LV_DISPLAY_ROTATE_EN)
    aic->rotate_en = true;
#endif

#if defined(LV_ROTATE_DEGREE)
    aic->rotate_degree = LV_ROTATE_DEGREE / 90;
#endif

    if (aic->rotate_degree > LV_DISPLAY_ROTATION_270) {
        LV_LOG_ERROR("unsupported rotation degree: %d, rotation disabled",
                     aic->rotate_degree * 90);
        aic->rotate_en = false;
        aic->rotate_degree = LV_DISPLAY_ROTATION_0;
    }

    if (lv_linux_drm_set_file(aic, "/dev/dri/card0"))
        return;

    if (aic->rotate_en) {
        aic->sync_ready = true;
        lv_thread_sync_init(&aic->sync);
        lv_thread_sync_init(&aic->sync_notify);
        lv_thread_init(&aic->thread, "de2-disp", LV_THREAD_PRIO_HIGH,
                       aic_display_thread, 8 * 1024, aic);
    }

#if LV_USE_PROFILER
    my_profiler_init();
#endif
#endif /* LVGL_MULTI_DISPLAY */
}
