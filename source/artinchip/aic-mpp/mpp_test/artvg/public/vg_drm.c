/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include "vg_drm.h"

#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include "mpp_disp.h"

/**********************
 *  STATIC PROTOTYPES
 **********************/
static int drm_open(const char * path);
static int drm_close(int fd);
static int drm_find_connector(drm_dev_t * drm_dev, int64_t connector_id);
static int drm_setup(drm_dev_t * drm_dev, const char * device_path,
                     int64_t connector_id);
static int drm_allocate_dumb(drm_dev_t * drm_dev, drm_buffer_t * buf);
static int drm_setup_buffers(drm_dev_t * drm_dev);
static int mpp_disp_setup(drm_dev_t * drm_dev);
static int mpp_disp_flush(drm_dev_t * drm_dev, int idx);

/**********************
 *   GLOBAL FUNCTIONS
 **********************/
int drm_device_open(drm_dev_t * drm_dev, const char * file, int64_t connector_id)
{
    int ret;

    ret = drm_setup(drm_dev, file, connector_id);
    if (ret) {
        return -1;
    }

    ret = drm_setup_buffers(drm_dev);
    if (ret) {
        VG_LOG_ERROR("DRM buffer allocation failed");
        drm_device_close(drm_dev);
        return -1;
    }

    ret = mpp_disp_setup(drm_dev);
    if (ret) {
        VG_LOG_ERROR("mpp_disp setup failed");
        drm_device_close(drm_dev);
        return -1;
    }

    return 0;
}

int drm_device_close(drm_dev_t * drm_dev)
{
    if (drm_dev->de_layer) {
        mpp_disp_layer_destroy(drm_dev->de_layer);
        drm_dev->de_layer = NULL;
    }

    if (drm_dev->de_output) {
        mpp_disp_output_destroy(drm_dev->de_output);
        drm_dev->de_output = NULL;
    }

    if (drm_dev->de_dev) {
        mpp_disp_device_destroy(drm_dev->de_dev);
        drm_dev->de_dev = NULL;
    }

    if (drm_dev->fd >= 0) {
        for (int i = 0; i < 2; i++) {
            if (drm_dev->drm_bufs[i].map != NULL) {
                munmap(drm_dev->drm_bufs[i].map, drm_dev->drm_bufs[i].size);
                drm_dev->drm_bufs[i].map = NULL;
            }

            if (drm_dev->drm_bufs[i].id > 0) {
                drmModeRmFB(drm_dev->fd, drm_dev->drm_bufs[i].id);
                drm_dev->drm_bufs[i].id = 0;
            }

            if (drm_dev->drm_bufs[i].handle > 0) {
                struct drm_mode_destroy_dumb dreq;
                memset(&dreq, 0, sizeof(dreq));
                dreq.handle = drm_dev->drm_bufs[i].handle;
                drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
                drm_dev->drm_bufs[i].handle = 0;
            }

            if (drm_dev->drm_bufs[i].fd > 0) {
                close(drm_dev->drm_bufs[i].fd);
                drm_dev->drm_bufs[i].fd = -1;
            }
        }

        drm_close(drm_dev->fd);
        drm_dev->fd = -1;
    }

    return 0;
}

int drm_wait_vsync(drm_dev_t * drm_dev)
{
    drmVBlank vbl = {0};
    int ret;

    if (drm_dev->flip_fd >= 0) {
        do {
            ret = mpp_disp_eventfd_wait(drm_dev->de_dev, drm_dev->flip_fd, -1);
        } while (ret == -EINTR);

        if (ret < 0) {
            VG_LOG_ERROR("wait flip failed: %d", ret);
            return -1;
        }

        drm_dev->flip_fd = -1;
        return 0;
    }

    /* The commit was skipped (repeat of the same buffer), so there is no
     * page-flip event.  Wait out the frame on our own fd instead. */
    vbl.request.type = DRM_VBLANK_RELATIVE;
    vbl.request.sequence = 1;

    ret = drmWaitVBlank(drm_dev->fd, &vbl);
    if (ret) {
        VG_LOG_ERROR("drmWaitVBlank failed: %s", strerror(errno));
        return -1;
    }

    return 0;
}

int drm_buffer_flush(drm_dev_t *drm_dev, int idx)
{
    return mpp_disp_flush(drm_dev, idx);
}

int drm_buffer_to_mpp_buffer(drm_dev_t * drm_dev, int idx, struct mpp_buf *buf)
{
    if (idx < 0 || idx >= 2) {
        VG_LOG_ERROR("Invalid buffer index: %d", idx);
        return -1;
    }

    buf->buf_type = MPP_DMA_BUF_FD;
    buf->size.width = drm_dev->width;
    buf->size.height = drm_dev->height;
    buf->fd[0] = drm_dev->drm_bufs[idx].fd;
    buf->stride[0] = drm_dev->drm_bufs[idx].pitch;
    buf->format = MPP_FMT_ARGB_8888; /* Using fixed format for now, could use drm_dev->drm_bufs[idx].fourcc */

    return 0;
}

void *drm_framebuffer_get_map(drm_dev_t * drm_dev, int id)
{
    /* Return buffer based on index, default to 0 if index is invalid */
    if (id >= 0 && id < 2) {
        return (void *)drm_dev->drm_bufs[id].map;
    } else {
        VG_LOG_WARN("Invalid framebuffer index: %d, using buffer 0", id);
        return (void *)drm_dev->drm_bufs[0].map;
    }
}

/**********************
 *   STATIC FUNCTIONS
 **********************/
static int drm_open(const char * path)
{
    int fd, flags;
    uint64_t has_dumb;
    int ret;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        VG_LOG_ERROR("cannot open \"%s\"", path);
        return -1;
    }

    /* set FD_CLOEXEC flag */
    if ((flags = fcntl(fd, F_GETFD)) < 0 ||
       fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
        VG_LOG_ERROR("fcntl FD_CLOEXEC failed");
        goto err;
    }

    /* check capability */
    ret = drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &has_dumb);
    if (ret < 0 || has_dumb == 0) {
        VG_LOG_ERROR("drmGetCap DRM_CAP_DUMB_BUFFER failed or \"%s\" doesn't have dumb buffer",
                     path);
        goto err;
    }

    return fd;
err:
    close(fd);
    return -1;
}

static int drm_close(int fd)
{
    close(fd);
    return 0;
}

static int drm_find_connector(drm_dev_t * drm_dev, int64_t connector_id)
{
    drmModeConnector * conn = NULL;
    drmModeRes * res;
    int i;

    if ((res = drmModeGetResources(drm_dev->fd)) == NULL) {
        VG_LOG_ERROR("drmModeGetResources() failed");
        return -1;
    }

    if (res->count_crtcs <= 0) {
        VG_LOG_ERROR("no Crtcs");
        goto free_res;
    }

    /* find all available connectors */
    for (i = 0; i < res->count_connectors; i++) {
        conn = drmModeGetConnector(drm_dev->fd, res->connectors[i]);
        if (!conn)
            continue;

        if (connector_id >= 0 && conn->connector_id != connector_id) {
            drmModeFreeConnector(conn);
            conn = NULL;
            continue;
        }

        if (conn->connection == DRM_MODE_CONNECTED)
            VG_LOG_TRACE("drm: connector %d: connected", conn->connector_id);
        else if (conn->connection == DRM_MODE_DISCONNECTED)
            VG_LOG_TRACE("drm: connector %d: disconnected", conn->connector_id);
        else if (conn->connection == DRM_MODE_UNKNOWNCONNECTION)
            VG_LOG_TRACE("drm: connector %d: unknownconnection", conn->connector_id);
        else
            VG_LOG_TRACE("drm: connector %d: unknown", conn->connector_id);

        if (conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0)
            break;

        drmModeFreeConnector(conn);
        conn = NULL;
    };

    if (!conn) {
        VG_LOG_ERROR("suitable connector not found");
        goto free_res;
    }

    drm_dev->mmWidth = conn->mmWidth;
    drm_dev->mmHeight = conn->mmHeight;
    drm_dev->width = conn->modes[0].hdisplay;
    drm_dev->height = conn->modes[0].vdisplay;

    drmModeFreeConnector(conn);
    drmModeFreeResources(res);

    return 0;

free_res:
    if (conn)
        drmModeFreeConnector(conn);
    drmModeFreeResources(res);

    return -1;
}

static int drm_setup(drm_dev_t * drm_dev, const char * device_path,
                     int64_t connector_id)
{
    int ret;

    drm_dev->fd = drm_open(device_path);
    if (drm_dev->fd < 0)
        return -1;

    ret = drm_find_connector(drm_dev, connector_id);
    if (ret) {
        VG_LOG_ERROR("available drm devices not found");
        goto err;
    }

    drm_dev->fourcc = DRM_FORMAT_ARGB8888;

    VG_LOG_INFO("drm: %dx%d (%dmm X% dmm) pixel format %c%c%c%c",
            drm_dev->width, drm_dev->height, drm_dev->mmWidth, drm_dev->mmHeight,
            (drm_dev->fourcc >> 0) & 0xff, (drm_dev->fourcc >> 8) & 0xff,
            (drm_dev->fourcc >> 16) & 0xff, (drm_dev->fourcc >> 24) & 0xff);

    return 0;

err:
    drm_device_close(drm_dev);
    return -1;
}

static int drm_allocate_dumb(drm_dev_t * drm_dev, drm_buffer_t * buf)
{
    struct drm_mode_create_dumb creq;
    struct drm_mode_map_dumb mreq;
    uint32_t handles[4] = {0}, pitches[4] = {0}, offsets[4] = {0};
    int ret;

    /* create dumb buffer */
    memset(&creq, 0, sizeof(creq));
    creq.width = drm_dev->width;
    creq.height = drm_dev->height;
    creq.bpp = 32;
    ret = drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq);
    if (ret < 0) {
        VG_LOG_ERROR("DRM_IOCTL_MODE_CREATE_DUMB fail");
        return -1;
    }

    buf->handle = creq.handle;
    buf->pitch = creq.pitch;
    buf->size = creq.size;
    buf->fourcc = drm_dev->fourcc; /* Copy pixel format from drm_dev */

    /* prepare buffer for memory mapping */
    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = creq.handle;
    ret = drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq);
    if (ret) {
        VG_LOG_ERROR("DRM_IOCTL_MODE_MAP_DUMB fail");
        return -1;
    }

    buf->offset = mreq.offset;
    VG_LOG_TRACE("dump buf size %lu pitch %u offset %u",
            buf->size, buf->pitch, buf->offset);

    /* perform actual memory mapping */
    buf->map = mmap(0, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_dev->fd, mreq.offset);
    if (buf->map == MAP_FAILED) {
        struct drm_mode_destroy_dumb dreq;
        VG_LOG_ERROR("mmap fail");
        /* Clean up dumb buffer and framebuffer resources on mmap failure */
        if (buf->id > 0) {
            drmModeRmFB(drm_dev->fd, buf->id);
            buf->id = 0;
        }
        memset(&dreq, 0, sizeof(dreq));
        dreq.handle = buf->handle;
        drmIoctl(drm_dev->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        buf->handle = 0;
        return -1;
    }

    /* clear the framebuffer to 0 (= full transparency in ARGB8888) */
    memset(buf->map, 0, creq.size);

    /* create framebuffer object for the dumb-buffer */
    handles[0] = creq.handle;
    pitches[0] = creq.pitch;
    offsets[0] = 0;
    ret = drmModeAddFB2(drm_dev->fd, drm_dev->width, drm_dev->height, drm_dev->fourcc,
                        handles, pitches, offsets, &buf->id, 0);
    if (ret) {
        VG_LOG_ERROR("drmModeAddFB fail");
        return -1;
    }

    ret = drmPrimeHandleToFD(drm_dev->fd, buf->handle, 0, &buf->fd);
    if (ret) {
        VG_LOG_ERROR("drmPrimeHandleToFD fail");
        return -1;
    }

    return 0;
}

static int drm_setup_buffers(drm_dev_t * drm_dev)
{
    int ret;

    /*Allocate DUMB buffers*/
    ret = drm_allocate_dumb(drm_dev, &drm_dev->drm_bufs[0]);
    if (ret)
        return ret;

    ret = drm_allocate_dumb(drm_dev, &drm_dev->drm_bufs[1]);
    if (ret)
        return ret;

    return 0;
}

static int mpp_disp_setup(drm_dev_t * drm_dev)
{
    drm_dev->flip_fd = -1;
    drm_dev->last_idx = -1;

    drm_dev->de_dev = mpp_disp_device_create(NULL);
    if (!drm_dev->de_dev) {
        VG_LOG_ERROR("mpp_disp_device_create failed");
        return -1;
    }

    drm_dev->de_output = mpp_disp_output_create(drm_dev->de_dev, MPP_DISP_FIRST_CRTC);
    if (!drm_dev->de_output) {
        VG_LOG_ERROR("mpp_disp_output_create failed");
        return -1;
    }

    drm_dev->de_layer = mpp_disp_layer_create(drm_dev->de_output);
    if (!drm_dev->de_layer) {
        VG_LOG_ERROR("mpp_disp_layer_create failed");
        return -1;
    }

    /* mpp_disp sets master on its own fd, ours has to give it up first */
    drmDropMaster(drm_dev->fd);

    return 0;
}

static int mpp_disp_flush(drm_dev_t * drm_dev, int idx)
{
    static bool modeset_done = false;
    struct mpp_buf buf = {0};
    struct mpp_disp_layer_config config = {
        .dst = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
        .src = {0, 0, (int)drm_dev->width, (int)drm_dev->height},
        .zpos = 1,
        /* ART output is straight (non-premultiplied) ARGB, so let the
         * display engine apply the alpha multiply (COVERAGE). */
        .blend_mode = MPP_DISP_BLEND_COVERAGE,
        .alpha.enable = 1,
        .alpha.mode = 0,      /* per-pixel alpha */
        .alpha.value = 255,
    };
    uint32_t flags = 0;
    int event_fd = -1;
    int ret;

    /* mpp_disp drops the atomic request when no layer state changed, and a
     * dropped request has no page-flip event to wait for.  The config below
     * is fully determined by idx, so a repeat of the same idx is exactly the
     * case mpp_disp would skip: skip the commit here too, and let
     * drm_wait_vsync() fall back to waiting for a vblank.
     *
     * The converse (a different idx always commits) relies on mpp_disp
     * setting fb_changed whenever the buffer fd differs, even when the
     * framebuffer is already in its cache. */
    if (idx == drm_dev->last_idx)
        return 0;

    if (drm_buffer_to_mpp_buffer(drm_dev, idx, &buf) != 0)
        return -1;

    config.buf = &buf;

    /* On first commit, do a modeset */
    if (!modeset_done) {
        flags = DRM_MODE_ATOMIC_ALLOW_MODESET;
        modeset_done = true;
    }

    ret = mpp_disp_layer_configure(drm_dev->de_layer, &config);
    if (ret) {
        VG_LOG_ERROR("mpp_disp_layer_configure failed: %d", ret);
        return ret;
    }

    /* Only take the eventfd on success: commit_async closes it and still
     * leaves it in *event_fd when the completion thread cannot be created. */
    ret = mpp_disp_commit_async(drm_dev->de_output, flags, &event_fd);
    if (ret) {
        VG_LOG_ERROR("mpp_disp_commit_async failed: %d", ret);
        return ret;
    }

    drm_dev->flip_fd = event_fd;
    drm_dev->last_idx = idx;

    VG_LOG_TRACE("Flush done");
    return 0;
}
