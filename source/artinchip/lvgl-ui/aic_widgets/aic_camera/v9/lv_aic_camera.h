/*
 * Copyright (c) 2023-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Zequan Liang <zequan.liang@artinchip.com>
 *
 * LVGL v9 AIC Camera widget
 */

#ifndef LV_AIC_CAMERA_H
#define LV_AIC_CAMERA_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/
#include "lvgl.h"
#if LVGL_VERSION_MAJOR == 9
#include <stdint.h>

#if LVGL_VERSION_MINOR >= 5
/* v9.5 hides lv_obj_t / lv_obj_class_t and the thread API behind private
 * headers, which the class definition below needs */
#include "../../aic_player/player_backend/player_backend_map.h"
#endif

/* VIN frame handed to lv_aic_camera_frame_cb (defined in aic_video_in.h) */
struct aic_vin_buf;

#define LV_AIC_CAMERA_CAM_NUM_MAX 4

/**********************
 *      TYPEDEFS
 **********************/

extern const lv_obj_class_t lv_aic_camera_class;

typedef enum {
    LV_AIC_CAM_VIN_DVP = 0,
    LV_AIC_CAM_VIN_CSI,
} lv_aic_camera_vin_t;

typedef struct {
    lv_obj_t obj;
    uint32_t format;
    uint32_t width;
    uint32_t height;
    int dev_id;  /* base capture device index: /dev/video<dev_id>, default 0 */
    int cam_num; /* number of cameras to capture, default 1 */
    int vin_type;
    struct aic_camera_ctx_s *aic_ctx;
} lv_aic_camera_t;

typedef int (*lv_aic_camera_frame_cb)(void *user_data, int cam_id, struct aic_vin_buf *buf,
                                      int index, int w, int h, int format);

typedef enum {
    LV_AIC_CAMERA_FORMAT_NV16,
    LV_AIC_CAMERA_FORMAT_NV12,
    LV_AIC_CAMERA_FORMAT_YUV400,
    _LV_AIC_CAMERA_FORMAT_LAST
} lv_aic_camera_format;

/**********************
 * GLOBAL PROTOTYPES
 **********************/

lv_obj_t *lv_aic_camera_create(lv_obj_t *parent);
lv_res_t lv_aic_camera_set_format(lv_obj_t *obj, lv_aic_camera_format format);
lv_res_t lv_aic_camera_set_sensor_fmt(lv_obj_t *obj, int width, int height);

lv_res_t lv_aic_camera_set_vin_type(lv_obj_t *obj, lv_aic_camera_vin_t type);

/* Base capture device: camera N uses /dev/video<dev_id + N>. Default 0.
 * Call before lv_aic_camera_open(). */
lv_res_t lv_aic_camera_set_dev_id(lv_obj_t *obj, int dev_id);

/* How many cameras this widget captures (1 .. LV_AIC_CAMERA_CAM_NUM_MAX).
 * Default 1. Call before lv_aic_camera_open().
 *
 *   1  - single camera: its frames are also shown on the video layer, exactly
 *        as lv_aic_camera always did.
 *   >1 - capture only: one VIN per camera, frames are delivered through the
 *        frame callback tagged with cam_id and NO video layer is created.
 *        The app is expected to composite the cameras itself and display the
 *        result (e.g. a 360-degree surround view). */
lv_res_t lv_aic_camera_set_cam_num(lv_obj_t *obj, int cam_num);
lv_res_t lv_aic_camera_open(lv_obj_t *obj);
lv_res_t lv_aic_camera_start(lv_obj_t *obj);
lv_res_t lv_aic_camera_stop(lv_obj_t *obj);
lv_res_t lv_aic_camera_display_start(lv_obj_t *obj);
lv_res_t lv_aic_camera_display_stop(lv_obj_t *obj);
/* Preview display mode:
 *   LV_AIC_CAM_DISPLAY_TILE   multi, tiled (4 cams 2x2; 2 cams side by side)
 *   LV_AIC_CAM_DISPLAY_STACK  multi, stacked vertically (2 cams only)
 *   0 .. cam_num-1            single camera, fills the whole widget area
 * Safe to call while running -- only the display layers change, the VINs are
 * not restarted and recording is not interrupted. */
#define LV_AIC_CAM_DISPLAY_TILE   (-1)
#define LV_AIC_CAM_DISPLAY_STACK  (-2)
lv_res_t lv_aic_camera_set_display(lv_obj_t *obj, int idx);

void lv_aic_camera_set_frame_callback(lv_obj_t *obj, lv_aic_camera_frame_cb cb, void *user_data);

/* Give a frame taken over in lv_aic_camera_frame_cb back to the capture device.
 * aic_vin_put_frame() only looks at buf->index, so filling just that is enough. */
int lv_aic_camera_put_frame(lv_obj_t *obj, int cam_id, struct aic_vin_buf *buf);

#endif
#ifdef __cplusplus
}
#endif

#endif /* LV_AIC_CAMERA_H */
