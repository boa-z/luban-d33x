/*
 * Copyright (C) 2025-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef LV_DISP_TYPES_H
#define LV_DISP_TYPES_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

#include "lvgl.h"
#include "src/osal/lv_os_private.h"

/* forward declarations for mpp_disp backend handles */
struct mpp_disp_device;
struct mpp_disp_output;
struct mpp_disp_layer;
struct mpp_buf;

/**********************
 *      TYPEDEFS
 **********************/
typedef struct {
    uint32_t handle;
    uint32_t pitch;
    uint32_t offset;
    uint32_t phy_addr;
    unsigned long int size;
    uint8_t * map;
    uint32_t id;
    int fd;
} drm_buffer_t;

typedef struct {
    int fd;

    uint32_t conn_id, enc_id, crtc_id, plane_id, crtc_idx;
    uint32_t width, height;
    uint32_t mmWidth, mmHeight;
    uint32_t fourcc;
    drmModeModeInfo mode;
    uint32_t blob_id;
    drmModeCrtc *saved_crtc;
    drmModeAtomicReq *req;
    drmEventContext drm_event_ctx;
    drmModePlane *plane;
    drmModeCrtc *crtc;
    drmModeConnector *conn;
    uint32_t count_plane_props;
    uint32_t count_crtc_props;
    uint32_t count_conn_props;
    drmModePropertyPtr plane_props[128];
    drmModePropertyPtr crtc_props[128];
    drmModePropertyPtr conn_props[128];
    drm_buffer_t drm_bufs[2]; /*DUMB buffers*/
} drm_dev_t;

typedef struct {
    drm_dev_t drm_dev;

    drm_buffer_t *draw_buf;
    drm_buffer_t *draw_buf2;
    uint32_t buf_id;
    /* eventfd of the async commit currently in flight, -1 when idle */
    int flip_fd;

    lv_thread_t thread;
    lv_thread_sync_t sync;
    lv_thread_sync_t sync_notify;
    bool exit_status;
    bool sync_ready;
    bool flush_act;

    bool rotate_en;
    int rotate_degree;

    int fps;

    /* mpp_disp backend objects, unused by the libdrm backend */
    struct mpp_disp_device *de_dev;
    struct mpp_disp_output *de_output;
    struct mpp_disp_layer *de_layer;

#ifdef LVGL_MULTI_DISPLAY
    uint8_t multi_slot;
    struct mpp_buf *mpp_bufs;
#endif
} aic_disp_t;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /*LV_DISP_TYPES_H*/
