/*
 * Copyright (c) 2023-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Zequan Liang <zequan.liang@artinchip.com>
 *
 * LVGL v9 AIC Camera widget — Linux port.
 * Captures frames through the mpp VIN API (aic_vin_*).
 *
 * Every camera gets its own VIN and its own display video layer, tiled inside
 * the widget (1 cam: full, 2: 2x1, 3-4: 2x2), and every frame is also handed
 * out through the frame callback tagged with cam_id so the app can record or
 * further process it.
 *
 * Like recorder_demo, one capture thread round-robins over all cameras, and
 * only the camera whose video layer is the last one commits (delay_commit), so
 * a round of frames is a single atomic commit.
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/prctl.h>
#include "lv_aic_camera.h"
#include "aic_ui.h"
#include <video/mpp_types.h>
#include "mpp_comm.h"
#include "aic_video_in.h"
#include "aic_render.h"

/* v9.5 added a thread name argument to lv_thread_init() */
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 5
#define AIC_CAMERA_THREAD_INIT(th, cb, ud) \
        lv_thread_init(th, "camera", LV_THREAD_PRIO_HIGH, cb, 4 * 1024, ud)
#else
#define AIC_CAMERA_THREAD_INIT(th, cb, ud) \
        lv_thread_init(th, LV_THREAD_PRIO_HIGH, cb, 4 * 1024, ud)
#endif

/**********************
 *      DEFINES
 **********************/

#define MY_CLASS      (&lv_aic_camera_class)
#define CAM_BUF_NUM   6
#define CAM_NUM_MAX   LV_AIC_CAMERA_CAM_NUM_MAX

/**********************
 *      TYPEDEFS
 **********************/

typedef enum {
    LV_AIC_CAMERA_STATUS_INIT,
    LV_AIC_CAMERA_STATUS_READY,
    LV_AIC_CAMERA_STATUS_START,
    LV_AIC_CAMERA_STATUS_RUNNING,
    LV_AIC_CAMERA_STATUS_STOP,
    LV_AIC_CAMERA_STATUS_DELETE,
    _LV_AIC_CAMERA_STATUS_LAST
} lv_aic_camera_status;

struct aic_camera_ctx_s {
    int w;
    int h;
    int buf_num;
    int cam_num;
    enum mpp_pixel_format pix_fmt;
    struct mpp_rect dst_rect;                     /* the widget's own area */
    /* every camera is shown on its own video layer, tiled inside dst_rect
     * (1 cam: full, 2: 2x1, 3-4: 2x2) */
    struct mpp_rect cam_rect[CAM_NUM_MAX];
    /* display mode: -1 = multi (tiled), >= 0 = single (only cam idx, over dst_rect) */
    volatile int display_idx;

    struct aic_vin *vin[CAM_NUM_MAX];
    struct aic_video_render *render[CAM_NUM_MAX]; /* one video layer per camera */
    /* Same trick as recorder_demo: every camera but the last only updates its
     * layer state, the last one commits, so the whole tile grid is one atomic
     * commit per frame instead of one commit per camera. */
    int delay_commit[CAM_NUM_MAX];

    /* one-frame delay per camera: which buffer went to the app last time */
    struct aic_vin_buf last_buf[CAM_NUM_MAX];
    int last_index[CAM_NUM_MAX];

    /* frames held back until the last camera of a capture round arrives, so the
     * app is fed one frame per camera per round (see send_frame_record()) */
    struct aic_vin_buf group_buf[CAM_NUM_MAX];
    int group_index[CAM_NUM_MAX];
    bool group_ready[CAM_NUM_MAX];

    /* ".fake" colour fill punched into the UI framebuffer for the video area.
     * Kept here (not on the stack) because the draw task is executed by the
     * draw unit's own thread after DRAW_MAIN returned. */
    char fill_src[128];

    lv_aic_camera_frame_cb frame_cb;
    void *frame_cb_data;

    volatile uint32_t status;
    volatile bool is_display;
    lv_mutex_t mutex;
    /* aic_vin has no internal locking: the capture thread and whoever the app
     * calls lv_aic_camera_put_frame() from both reach put_frame */
    lv_mutex_t qbuf_mutex;
    lv_thread_sync_t video_sync;
    lv_thread_t video_thread;
    lv_thread_sync_t video_exit_sync;
    bool thread_started;
};

/**********************
 *  STATIC PROTOTYPES
 * **********************/

static void lv_aic_camera_constructor(const lv_obj_class_t *class_p, lv_obj_t *obj);
static void lv_aic_camera_destructor(const lv_obj_class_t *class_p, lv_obj_t *obj);
static void lv_aic_camera_event(const lv_obj_class_t *class_p, lv_event_t *e);

static enum mpp_pixel_format camera_format_to_mpp(lv_aic_camera_format format);
static void lv_camera_update_dst_rect(struct aic_camera_ctx_s *aic_ctx, lv_obj_t *obj);
static void lv_camera_update_fill_src(struct aic_camera_ctx_s *aic_ctx, int w, int h,
                                      uint32_t color);
static void lv_camera_apply_layout(struct aic_camera_ctx_s *aic_ctx);
static int lv_camera_render_create(struct aic_camera_ctx_s *aic_ctx, lv_obj_t *obj);
static void lv_camera_render_destroy(struct aic_camera_ctx_s *aic_ctx);
static int lv_camera_put_frame(struct aic_camera_ctx_s *aic_ctx, int cam_id,
                               struct aic_vin_buf *buf);
static void lv_camera_fill_frame(struct aic_camera_ctx_s *aic_ctx, struct aic_vin_buf *buf,
                                 struct mpp_frame *frame);
static void send_frame_record(struct aic_camera_ctx_s *aic_ctx, int cam_id);
static void lv_camera_capture_one(struct aic_camera_ctx_s *aic_ctx, int cam_id);
static void lv_camera_capture_entry(void *ptr);

/**********************
 *  CLASS DEFINITION
 **********************/

const lv_obj_class_t lv_aic_camera_class = {
    .constructor_cb = lv_aic_camera_constructor,
    .destructor_cb = lv_aic_camera_destructor,
    .event_cb = lv_aic_camera_event,
    .width_def = LV_SIZE_CONTENT,
    .height_def = LV_SIZE_CONTENT,
    .instance_size = sizeof(lv_aic_camera_t),
    .base_class = &lv_obj_class,
    .name = "aic_camera",
};

/**********************
 *  PUBLIC API
 * **********************/

lv_obj_t *lv_aic_camera_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_class_create_obj(MY_CLASS, parent);
    lv_obj_class_init_obj(obj);
    return obj;
}

lv_res_t lv_aic_camera_set_sensor_fmt(lv_obj_t *obj, int width, int height)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;

    camera->width = width;
    camera->height = height;
    return LV_RES_OK;
}

lv_res_t lv_aic_camera_set_format(lv_obj_t *obj, lv_aic_camera_format format)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    camera->format = format;
    return LV_RES_OK;
}

lv_res_t lv_aic_camera_set_vin_type(lv_obj_t *obj, lv_aic_camera_vin_t type)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    camera->vin_type = type;
    return LV_RES_OK;
}

lv_res_t lv_aic_camera_set_dev_id(lv_obj_t *obj, int dev_id)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    camera->dev_id = dev_id;
    return LV_RES_OK;
}

lv_res_t lv_aic_camera_set_cam_num(lv_obj_t *obj, int cam_num)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;

    if (cam_num < 1)
        cam_num = 1;
    else if (cam_num > CAM_NUM_MAX)
        cam_num = CAM_NUM_MAX;

    camera->cam_num = cam_num;
    return LV_RES_OK;
}

/*
 * Create the video render layer(s) and the underlying mpp_disp device.
 * Idempotent: does nothing when the layers already exist.
 */
static int lv_camera_render_create(struct aic_camera_ctx_s *aic_ctx, lv_obj_t *obj)
{
    struct mpp_size screen;
    int i;

    if (aic_ctx->render[0])
        return 0;

    lv_camera_update_dst_rect(aic_ctx, obj);

    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (aic_video_render_create(&aic_ctx->render[i]) < 0) {
            LV_LOG_ERROR("aic_video_render_create failed for cam %d", i);
            goto err;
        }

        /* layer_id = this camera's hardware video layer (zpos), dev_id = the
         * display device (not the camera) */
        if (aic_video_render_init(aic_ctx->render[i], i, 0) < 0) {
            LV_LOG_ERROR("aic_video_render_init failed for cam %d", i);
            goto err;
        }

        if (i == 0 && aic_video_render_get_screen_size(aic_ctx->render[i], &screen) == 0)
            LV_LOG_INFO("screen: %dx%d", screen.width, screen.height);

        LV_LOG_USER("cam %d: layer %d created", i, i);
    }

    lv_camera_apply_layout(aic_ctx);
    return 0;

err:
    lv_camera_render_destroy(aic_ctx);
    return -1;
}

/*
 * Destroy the video render layer(s).  When this was the last user of the
 * shared mpp_disp device, mpp_disp_device_destroy() unregisters the client
 * from mpp_disp_server, which drops the server-side fb cache (and with it
 * any decoder frame still referenced there).
 */
static void lv_camera_render_destroy(struct aic_camera_ctx_s *aic_ctx)
{
    int i;

    for (i = 0; i < CAM_NUM_MAX; i++) {
        if (aic_ctx->render[i]) {
            aic_video_render_destroy(aic_ctx->render[i]);
            aic_ctx->render[i] = NULL;
        }
    }
}

lv_res_t lv_aic_camera_open(lv_obj_t *obj)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx = camera->aic_ctx;
    struct aic_vin_attr attr;
    int i;

    if (aic_ctx == NULL) {
        aic_ctx = lv_malloc(sizeof(struct aic_camera_ctx_s));
        if (aic_ctx == NULL) {
            LV_LOG_ERROR("lv_aic_camera_open: alloc failed");
            return LV_RES_INV;
        }
        lv_memset(aic_ctx, 0, sizeof(struct aic_camera_ctx_s));
        aic_ctx->status = LV_AIC_CAMERA_STATUS_INIT;
        aic_ctx->display_idx = -1;		/* multi by default */
        for (i = 0; i < CAM_NUM_MAX; i++)
            aic_ctx->last_index[i] = -1;
    }

    if (aic_ctx->status != LV_AIC_CAMERA_STATUS_INIT) {
        LV_LOG_WARN("camera already opened, status=%d", aic_ctx->status);
        return LV_RES_OK;
    }

    if (camera->cam_num < 1)
        camera->cam_num = 1;
    else if (camera->cam_num > CAM_NUM_MAX)
        camera->cam_num = CAM_NUM_MAX;
    aic_ctx->cam_num = camera->cam_num;

    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (aic_vin_create(&aic_ctx->vin[i]) < 0) {
            LV_LOG_ERROR("aic_vin_create failed for cam %d", i);
            goto camera_error;
        }

        if (aic_vin_init(aic_ctx->vin[i], camera->dev_id + i,
                         camera->vin_type == LV_AIC_CAM_VIN_CSI ?
                         AIC_VIN_CSI : AIC_VIN_DVP) < 0) {
            LV_LOG_ERROR("aic_vin_init failed for cam %d (video%d)", i, camera->dev_id + i);
            goto camera_error;
        }

        /* width/height <= 0 means "keep the sensor's current format";
         * framerate 0 means "keep the sensor's current frame rate". */
        lv_memset(&attr, 0, sizeof(attr));
        attr.width = camera->width;
        attr.height = camera->height;
        attr.pix_fmt = camera_format_to_mpp(camera->format);
        attr.buf_num = CAM_BUF_NUM;

        if (aic_vin_set_attr(aic_ctx->vin[i], &attr) < 0) {
            LV_LOG_ERROR("aic_vin_set_attr failed for cam %d", i);
            goto camera_error;
        }

        aic_vin_get_attr(aic_ctx->vin[i], &attr);
        if (i == 0) {
            /* all cameras are opened with the same attributes */
            aic_ctx->w = attr.width;
            aic_ctx->h = attr.height;
            aic_ctx->buf_num = attr.buf_num;
            aic_ctx->pix_fmt = attr.pix_fmt;
        }
    }

    LV_LOG_INFO("camera capture: %d cams, %dx%d fmt=%d buf_num=%d", aic_ctx->cam_num,
                aic_ctx->w, aic_ctx->h, aic_ctx->pix_fmt, aic_ctx->buf_num);

    /* Capture plus display: every camera gets its own video layer, tiled inside
     * the widget. Only the last camera commits (delay_commit), so all tiles are
     * updated by a single atomic commit per frame - the layout and the commit
     * trick are the same as recorder_demo's.
     * Note: this needs one hardware layer per camera *below* the UI layer, so
     * the UI layer's zpos must be higher than (cam_num - 1). */
    if (lv_camera_render_create(aic_ctx, obj) < 0)
        goto camera_error;

    camera->aic_ctx = aic_ctx;
    lv_mutex_init(&aic_ctx->mutex);
    lv_mutex_init(&aic_ctx->qbuf_mutex);
    lv_thread_sync_init(&aic_ctx->video_sync);
    lv_thread_sync_init(&aic_ctx->video_exit_sync);

    if (AIC_CAMERA_THREAD_INIT(&aic_ctx->video_thread, lv_camera_capture_entry,
                               aic_ctx) != LV_RESULT_OK) {
        LV_LOG_ERROR("camera thread create failed");
    } else {
        aic_ctx->thread_started = true;
    }

    aic_ctx->status = LV_AIC_CAMERA_STATUS_READY;
    lv_obj_refresh_self_size(obj);
    return LV_RES_OK;

camera_error:
    lv_camera_render_destroy(aic_ctx);
    for (i = 0; i < CAM_NUM_MAX; i++) {
        if (aic_ctx->vin[i]) {
            aic_vin_destroy(aic_ctx->vin[i]);
            aic_ctx->vin[i] = NULL;
        }
    }
    lv_free(aic_ctx);
    camera->aic_ctx = NULL;
    return LV_RES_INV;
}

lv_res_t lv_aic_camera_start(lv_obj_t *obj)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx = camera->aic_ctx;

    if (aic_ctx && aic_ctx->status == LV_AIC_CAMERA_STATUS_READY) {
        lv_mutex_lock(&aic_ctx->mutex);
        aic_ctx->status = LV_AIC_CAMERA_STATUS_START;
        lv_mutex_unlock(&aic_ctx->mutex);
        lv_thread_sync_signal(&aic_ctx->video_sync);
        return LV_RES_OK;
    }
    LV_LOG_WARN("camera start: invalid status");
    return LV_RES_INV;
}

lv_res_t lv_aic_camera_display_start(lv_obj_t *obj)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx;

    if (!camera || !camera->aic_ctx)
        return LV_RES_INV;

    aic_ctx = camera->aic_ctx;

    /*
     * display_stop() destroys the video layers (and with the last one the
     * mpp_disp device/client), so coming back from the playback screen has
     * to create them again before feeding frames.
     */
    lv_mutex_lock(&aic_ctx->mutex);
    if (!aic_ctx->render[0] && lv_camera_render_create(aic_ctx, obj) < 0) {
        lv_mutex_unlock(&aic_ctx->mutex);
        return LV_RES_INV;
    }
    aic_ctx->is_display = 1;
    lv_camera_apply_layout(aic_ctx);
    lv_mutex_unlock(&aic_ctx->mutex);
    return LV_RES_OK;
}

lv_res_t lv_aic_camera_display_stop(lv_obj_t *obj)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx;

    if (!camera || !camera->aic_ctx)
        return LV_RES_INV;

    aic_ctx = camera->aic_ctx;
    /*
     * Stop rendering and destroy the video layers.  The capture thread only
     * touches render[] while holding the same mutex, so this cannot race
     * with aic_video_render_rend().  Destroying the last layer also destroys
     * the shared mpp_disp device, which unregisters the client and makes the
     * display server drop its framebuffer cache (including any imported
     * decoder frame).
     */
    lv_mutex_lock(&aic_ctx->mutex);
    aic_ctx->is_display = 0;
    lv_camera_render_destroy(aic_ctx);
    lv_mutex_unlock(&aic_ctx->mutex);
    return LV_RES_OK;
}

/*
 * Set the preview display mode (safe to call while the camera is running):
 *   idx < 0    multi: each camera gets its own tile
 *   idx >= 0   single: show only camera idx, filling the whole widget area
 * Only the display layers' rect and on/off change -- the VINs are not
 * restarted and recording is not interrupted.
 */
lv_res_t lv_aic_camera_set_display(lv_obj_t *obj, int idx)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx;

    if (!camera || !camera->aic_ctx)
        return LV_RES_INV;

    aic_ctx = camera->aic_ctx;
    if (idx >= aic_ctx->cam_num)
        idx = LV_AIC_CAM_DISPLAY_TILE;	/* out of range: fall back to tiled */

    /*
     * Hold the mutex across the layout update as well: the capture thread
     * configures/commits the same layers from inside aic_video_render_rend()
     * under this lock, and a torn layer state would show up as a flicker.
     */
    lv_mutex_lock(&aic_ctx->mutex);
    aic_ctx->display_idx = idx;
    lv_camera_apply_layout(aic_ctx);
    lv_mutex_unlock(&aic_ctx->mutex);

    LV_LOG_USER("set display: idx=%d (cam_num=%d)", idx, aic_ctx->cam_num);
    return LV_RES_OK;
}

void lv_aic_camera_set_frame_callback(lv_obj_t *obj, lv_aic_camera_frame_cb cb, void *user_data)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    if (!camera->aic_ctx)
        return;
    camera->aic_ctx->frame_cb = cb;
    camera->aic_ctx->frame_cb_data = user_data;

    LV_LOG_INFO("set frame callback: %p", cb);
}

lv_res_t lv_aic_camera_stop(lv_obj_t *obj)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx = camera->aic_ctx;

    if (aic_ctx && aic_ctx->status == LV_AIC_CAMERA_STATUS_RUNNING) {
        lv_mutex_lock(&aic_ctx->mutex);
        aic_ctx->status = LV_AIC_CAMERA_STATUS_STOP;
        lv_mutex_unlock(&aic_ctx->mutex);
    }
    return LV_RES_OK;
}

int lv_aic_camera_put_frame(lv_obj_t *obj, int cam_id, struct aic_vin_buf *buf)
{
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx;

    if (!camera || !camera->aic_ctx || !buf)
        return -1;

    aic_ctx = camera->aic_ctx;
    if (cam_id < 0 || cam_id >= aic_ctx->cam_num || !aic_ctx->vin[cam_id] ||
        aic_ctx->status == LV_AIC_CAMERA_STATUS_STOP ||
        aic_ctx->status == LV_AIC_CAMERA_STATUS_DELETE)
        return -1;

    return lv_camera_put_frame(aic_ctx, cam_id, buf);
}

/**********************
 *  STATIC FUNCTIONS
 * **********************/

static enum mpp_pixel_format camera_format_to_mpp(lv_aic_camera_format format)
{
    switch (format) {
    case LV_AIC_CAMERA_FORMAT_NV16:
        return MPP_FMT_NV16;
    case LV_AIC_CAMERA_FORMAT_NV12:
        return MPP_FMT_NV12;
    default:
        return MPP_FMT_NV12;
    }
}

/*
 * Fit a src_w:src_h image into box keeping its aspect ratio (letterboxed and
 * centred inside box), so a 16:9 frame is never stretched into a tile that has
 * a different shape.  Sizes are kept even -- YUV subsampling needs that.
 */
static struct mpp_rect lv_camera_fit(struct mpp_rect box, int src_w, int src_h)
{
    struct mpp_rect r = box;

    if (box.width <= 0 || box.height <= 0 || src_w <= 0 || src_h <= 0)
        return r;

    if ((int64_t)box.width * src_h > (int64_t)box.height * src_w) {
        /* box is wider than the image: height is the limit */
        r.width  = (int)((int64_t)box.height * src_w / src_h);
        r.height = box.height;
    } else {
        /* width is the limit */
        r.width  = box.width;
        r.height = (int)((int64_t)box.width * src_h / src_w);
    }

    r.width  &= ~1;
    r.height &= ~1;
    r.x = box.x + (box.width - r.width) / 2;
    r.y = box.y + (box.height - r.height) / 2;
    return r;
}

/*
 * Is this camera's layer meant to be on screen?  Single mode shows exactly one
 * layer; anything negative is a multi-camera layout that shows all of them.
 *
 * The set_on_off() in lv_camera_apply_layout() and the rend() gate in
 * lv_camera_capture_one() have to agree on this.  Turning a layer off is not
 * enough on its own: disp_video_render_rend() never looks at enabled and
 * configures the layer again on the very next frame, so a camera that is still
 * being fed comes straight back on screen -- that is why switching to single
 * mode used to leave the other tiles visible.
 */
static int lv_camera_is_shown(struct aic_camera_ctx_s *aic_ctx, int cam_id)
{
    return (aic_ctx->display_idx < 0) || (cam_id == aic_ctx->display_idx);
}

/*
 * Compute each camera's cam_rect from display_idx:
 *   display_idx >= 0                       single: every cam rect is the whole
 *                                          dst_rect (only the selected shows)
 *   display_idx == LV_AIC_CAM_DISPLAY_STACK  multi, stacked vertically
 *   display_idx == LV_AIC_CAM_DISPLAY_TILE   multi, tiled (1 cam fills,
 *                                            2 cams side by side, 3-4 cams 2x2)
 */
static void lv_camera_layout(struct aic_camera_ctx_s *aic_ctx)
{
    int idx = aic_ctx->display_idx;
    int i, cols, rows, cw, ch;
    int src_w = aic_ctx->w, src_h = aic_ctx->h;

    if (idx >= 0) {			/* single camera: fills the whole area */
        for (i = 0; i < aic_ctx->cam_num; i++)
            aic_ctx->cam_rect[i] = aic_ctx->dst_rect;
        return;
    }

    if (idx == LV_AIC_CAM_DISPLAY_STACK) {	/* multi, stacked vertically */
        cols = 1;
        rows = aic_ctx->cam_num;
    } else {
        /* Tile the widget area: 1 camera fills it, 2 cameras 2x1,
         * 3-4 cameras 2x2 (same rule as recorder_demo, inside the widget). */
        cols = (aic_ctx->cam_num <= 2) ? aic_ctx->cam_num : 2;
        rows = (aic_ctx->cam_num <= 2) ? 1 : 2;
    }

    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    cw = aic_ctx->dst_rect.width / cols;
    ch = aic_ctx->dst_rect.height / rows;
    if (cw <= 0 || ch <= 0)
        return;

    for (i = 0; i < aic_ctx->cam_num; i++) {
        struct mpp_rect box;

        box.x = aic_ctx->dst_rect.x + (i % cols) * cw;
        box.y = aic_ctx->dst_rect.y + (i / cols) * ch;
        box.width  = cw;
        box.height = ch;

        /*
         * Only the 2-camera layouts are letterboxed: side-by-side and stacked
         * tiles are much wider/taller than 16:9, so filling them outright
         * would visibly stretch the picture.  The 4-camera 2x2 tiles and the
         * single-camera view keep the original "fill the box" behaviour.
         */
        if (aic_ctx->cam_num == 2)
            aic_ctx->cam_rect[i] = lv_camera_fit(box, src_w, src_h);
        else
            aic_ctx->cam_rect[i] = box;
    }
}

/*
 * Apply the current layout to all video layers.
 * Only touches the display layers' rect and on/off -- the VINs and recording
 * are left alone.  In single mode the other cameras are set_on_off(0) and the
 * mpp backend really takes those layers off screen.
 */
static void lv_camera_apply_layout(struct aic_camera_ctx_s *aic_ctx)
{
    int idx = aic_ctx->display_idx;
    int i;

    lv_camera_layout(aic_ctx);

    for (i = 0; i < aic_ctx->cam_num; i++) {
        int d;

        if (!aic_ctx->render[i])
            continue;

        aic_video_render_set_dis_rect(aic_ctx->render[i], &aic_ctx->cam_rect[i]);
        aic_video_render_set_on_off(aic_ctx->render[i], lv_camera_is_shown(aic_ctx, i));

        /*
         * Only the camera whose delay_commit is 0 actually dispatches the
         * commit, so the layout change reaches the DE only through it.
         * Multi mode: the last camera commits (as in recorder_demo).
         * Single mode: the visible camera must commit itself -- otherwise
         * the other cameras are blanked and nobody commits at all.
         */
        d = (idx < 0) ? ((i < aic_ctx->cam_num - 1) ? 1 : 0)
                      : ((i == idx) ? 0 : 1);
        aic_ctx->delay_commit[i] = d;
        aic_video_render_control(aic_ctx->render[i], AIC_RENDER_CMD_DELAY_COMMIT, &d);
    }
}

static void lv_camera_update_dst_rect(struct aic_camera_ctx_s *aic_ctx, lv_obj_t *obj)
{
    lv_area_t fill_area = {0};

    lv_obj_update_layout(obj);
    lv_obj_get_coords(obj, &fill_area);

    aic_ctx->dst_rect.x = fill_area.x1;
    aic_ctx->dst_rect.y = fill_area.y1;
    aic_ctx->dst_rect.width = fill_area.x2 - fill_area.x1 + 1;
    aic_ctx->dst_rect.height = fill_area.y2 - fill_area.y1 + 1;

    /* fallback: widget on hidden tab may return 0 coords */
    if (aic_ctx->dst_rect.width <= 0)
        aic_ctx->dst_rect.width = aic_ctx->w;
    if (aic_ctx->dst_rect.height <= 0)
        aic_ctx->dst_rect.height = aic_ctx->h;

    lv_camera_layout(aic_ctx);
}

/* the single place a VIN buffer is handed back, so the lock covers every path */
static int lv_camera_put_frame(struct aic_camera_ctx_s *aic_ctx, int cam_id,
                               struct aic_vin_buf *buf)
{
    int ret;

    lv_mutex_lock(&aic_ctx->qbuf_mutex);
    ret = aic_vin_put_frame(aic_ctx->vin[cam_id], buf);
    lv_mutex_unlock(&aic_ctx->qbuf_mutex);

    return ret;
}

static void lv_camera_fill_frame(struct aic_camera_ctx_s *aic_ctx, struct aic_vin_buf *buf,
                                 struct mpp_frame *frame)
{
    int i;

    lv_memset(frame, 0, sizeof(*frame));
    frame->id = buf->index;
    frame->pts = buf->pts;
    frame->buf.buf_type = MPP_DMA_BUF_FD;
    frame->buf.size.width = buf->width;
    frame->buf.size.height = buf->height;
    frame->buf.crop_en = 1;
    frame->buf.crop.x = 0;
    frame->buf.crop.y = 0;
    frame->buf.crop.width = buf->width;
    frame->buf.crop.height = buf->height;
    frame->buf.stride[0] = buf->stride[0];
    frame->buf.stride[1] = buf->stride[1];
    frame->buf.stride[2] = 0;
    frame->buf.format = aic_ctx->pix_fmt;
    for (i = 0; i < buf->nplanes && i < 3; i++)
        frame->buf.fd[i] = buf->fd[i];
}

static void send_frame_record(struct aic_camera_ctx_s *aic_ctx, int cam_id)
{
    int i, ret;

    if (aic_ctx->last_index[cam_id] < 0)
        return;

    /* last_buf[]/last_index[] are about to be overwritten with the frame that
     * was just dequeued, so keep the previous one in the group slot */
    aic_ctx->group_buf[cam_id] = aic_ctx->last_buf[cam_id];
    aic_ctx->group_index[cam_id] = aic_ctx->last_index[cam_id];
    aic_ctx->group_ready[cam_id] = true;

    /* Several cameras: only the camera that closes the round (delay_commit == 0)
     * flushes the group. */
    if (aic_ctx->cam_num > 1 && cam_id != aic_ctx->cam_num - 1)
        return;

    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (!aic_ctx->group_ready[i])
            continue;
        aic_ctx->group_ready[i] = false;

        ret = aic_ctx->frame_cb(aic_ctx->frame_cb_data, i, &aic_ctx->group_buf[i],
                                aic_ctx->group_index[i], aic_ctx->w, aic_ctx->h,
                                aic_ctx->pix_fmt);
        if (ret != 0) {
            /* the app refused it: requeue that camera's buffer as-is */
            lv_camera_put_frame(aic_ctx, i, &aic_ctx->group_buf[i]);
        }
    }
}

static void lv_camera_capture_one(struct aic_camera_ctx_s *aic_ctx, int cam_id)
{
    struct aic_vin_buf buf;
    struct mpp_frame frame;

    if (aic_vin_get_frame(aic_ctx->vin[cam_id], &buf) != 0) {
        usleep(5000);
        return;
    }

    lv_camera_fill_frame(aic_ctx, &buf, &frame);

    /*
     * Only feed the layers that are meant to be visible; see
     * lv_camera_is_shown().  The mutex is shared with display_stop(), which
     * destroys render[] -- holding it across the rend() call keeps the
     * pointer valid.
     */
    lv_mutex_lock(&aic_ctx->mutex);
    if (aic_ctx->is_display && aic_ctx->render[cam_id] &&
        lv_camera_is_shown(aic_ctx, cam_id))
        aic_video_render_rend(aic_ctx->render[cam_id], &frame);
    lv_mutex_unlock(&aic_ctx->mutex);

    /* send the PREVIOUS frame to the app (1-frame delay), grouped per round */
    send_frame_record(aic_ctx, cam_id);

    aic_ctx->last_buf[cam_id] = buf;
    aic_ctx->last_index[cam_id] = buf.index;
}

static void lv_camera_capture_entry(void *ptr)
{
    struct aic_camera_ctx_s *aic_ctx = (struct aic_camera_ctx_s *)ptr;
    int i;

    prctl(PR_SET_NAME, "camera", 0, 0, 0);
    lv_thread_sync_wait(&aic_ctx->video_sync);

    if (aic_ctx->status == LV_AIC_CAMERA_STATUS_STOP)
        goto thread_exit;

    if (!aic_ctx->frame_cb) {
        LV_LOG_ERROR("set recorder frame_cb failed");
        goto thread_exit;
    }

    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (aic_vin_start(aic_ctx->vin[i]) < 0) {
            LV_LOG_ERROR("aic_vin_start failed for cam %d", i);
            goto thread_exit;
        }
    }

    lv_mutex_lock(&aic_ctx->mutex);
    aic_ctx->status = LV_AIC_CAMERA_STATUS_RUNNING;
    aic_ctx->is_display = 1;
    lv_mutex_unlock(&aic_ctx->mutex);

    while (aic_ctx->status == LV_AIC_CAMERA_STATUS_RUNNING) {
        for (i = 0; i < aic_ctx->cam_num; i++)
            lv_camera_capture_one(aic_ctx, i);
    }

thread_exit:
    lv_mutex_lock(&aic_ctx->mutex);
    aic_ctx->status = LV_AIC_CAMERA_STATUS_DELETE;
    lv_mutex_unlock(&aic_ctx->mutex);
    lv_thread_sync_signal(&aic_ctx->video_exit_sync);
}

/**********************
 *  CLASS CALLBACKS
 * **********************/

static void lv_aic_camera_constructor(const lv_obj_class_t *class_p, lv_obj_t *obj)
{
    LV_UNUSED(class_p);
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    camera->format = LV_AIC_CAMERA_FORMAT_NV12;
    camera->dev_id = 0;
    camera->cam_num = 1;
    camera->vin_type = LV_AIC_CAM_VIN_DVP;
    camera->aic_ctx = NULL;
}

static void lv_aic_camera_destructor(const lv_obj_class_t *class_p, lv_obj_t *obj)
{
    LV_UNUSED(class_p);
    LV_TRACE_OBJ_CREATE("begin");

    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx = camera->aic_ctx;
    int i;

    if (!aic_ctx) {
        LV_TRACE_OBJ_CREATE("finished (null ctx)");
        return;
    }

    /* 1. Notify the capture thread to stop */
    lv_mutex_lock(&aic_ctx->mutex);
    aic_ctx->status = LV_AIC_CAMERA_STATUS_STOP;
    lv_mutex_unlock(&aic_ctx->mutex);

    /* 2. Stop streaming first to unblock get_frame */
    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (aic_ctx->vin[i])
            aic_vin_stop(aic_ctx->vin[i]);
    }

    /* 3. Wake the thread in case it hasn't started */
    lv_thread_sync_signal(&aic_ctx->video_sync);

    /* 4. Wait for the thread to exit, then delete it */
    if (aic_ctx->thread_started) {
        lv_thread_sync_wait(&aic_ctx->video_exit_sync);
        lv_thread_sync_delete(&aic_ctx->video_exit_sync);
        lv_thread_delete(&aic_ctx->video_thread);
    }
    lv_thread_sync_delete(&aic_ctx->video_sync);

    /* 5. Tear down render before vin: the renderer holds the dmabufs it was
     *    handed and releases them (AICFB_RM_DMABUF) in destroy(). */
    lv_camera_render_destroy(aic_ctx);
    for (i = 0; i < aic_ctx->cam_num; i++) {
        if (aic_ctx->vin[i]) {
            aic_vin_destroy(aic_ctx->vin[i]);
            aic_ctx->vin[i] = NULL;
        }
    }

    /* release the placeholder file behind the ".fake" fill (v9.5 only) */
    if (aic_ctx->fill_src[0])
        FAKE_IMAGE_UNREF(aic_ctx->fill_src);

    lv_mutex_delete(&aic_ctx->mutex);
    lv_mutex_delete(&aic_ctx->qbuf_mutex);
    lv_free(aic_ctx);

    LV_TRACE_OBJ_CREATE("finished");
}

/*
 * Point aic_ctx->fill_src at the ".fake" placeholder for this size, releasing
 * the previous one only once the new name is in place.
 *
 * The name has to outlive this call.  With LV_USE_OS the draw task runs on the
 * draw unit's own thread, long after DRAW_MAIN returned: a stack buffer gets
 * clobbered there, the ".fake" suffix is lost, the draw falls back to the
 * decoder and the resulting buffer has no colour format.
 *
 * FAKE_IMAGE_SET() also creates the placeholder file v9.5 needs -- it opens the
 * image before asking the decoders, so a name with no file behind it would
 * never produce a draw task.  Only v9.5 ref-counts that file, so on the other
 * trees FAKE_IMAGE_UNREF() is a no-op.
 */
static void lv_camera_update_fill_src(struct aic_camera_ctx_s *aic_ctx, int w, int h,
                                      uint32_t color)
{
    char old_src[sizeof(aic_ctx->fill_src)];

    strncpy(old_src, aic_ctx->fill_src, sizeof(old_src));
    old_src[sizeof(old_src) - 1] = '\0';

    FAKE_IMAGE_SET(aic_ctx->fill_src, sizeof(aic_ctx->fill_src), w, h, 0, color);

    /* strncmp, not strcmp: both sides are NUL terminated and the same size, so
     * this is the same comparison without the unbounded form the project bans */
    if (old_src[0] && strncmp(old_src, aic_ctx->fill_src, sizeof(old_src)) != 0)
        FAKE_IMAGE_UNREF(old_src);
}

static void lv_aic_camera_event(const lv_obj_class_t *class_p, lv_event_t *e)
{
    LV_UNUSED(class_p);

    lv_event_code_t code = lv_event_get_code(e);
    lv_result_t res = lv_obj_event_base(MY_CLASS, e);
    if (res != LV_RESULT_OK)
        return;

    lv_obj_t *obj = lv_event_get_current_target(e);
    lv_aic_camera_t *camera = (lv_aic_camera_t *)obj;
    struct aic_camera_ctx_s *aic_ctx = camera->aic_ctx;

    if (!aic_ctx)
        return;

    if (code == LV_EVENT_GET_SELF_SIZE) {
        lv_point_t *p = lv_event_get_param(e);
        p->x = aic_ctx->w;
        p->y = aic_ctx->h;
    } else if (code == LV_EVENT_DRAW_MAIN) {
        lv_area_t fill_area;
        int i;

        /* the widget may have been moved/resized: re-tile the video layers */
        lv_camera_update_dst_rect(aic_ctx, obj);
        for (i = 0; i < aic_ctx->cam_num; i++) {
            if (aic_ctx->render[i])
                aic_video_render_set_dis_rect(aic_ctx->render[i], &aic_ctx->cam_rect[i]);
        }

        lv_obj_get_coords(obj, &fill_area);

        uint8_t bg_opa = lv_obj_get_style_bg_opa(obj, LV_PART_MAIN);
        lv_color_t bg_color = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
        uint32_t color =
            (bg_opa << 24) | (bg_color.red << 16) | (bg_color.green << 8) | bg_color.blue;

        lv_camera_update_fill_src(aic_ctx, (int)(fill_area.x2 - fill_area.x1 + 1),
                                  (int)(fill_area.y2 - fill_area.y1 + 1), color);

        lv_draw_image_dsc_t draw_dsc;
        lv_draw_image_dsc_init(&draw_dsc);
        lv_obj_init_draw_image_dsc(obj, LV_PART_MAIN, &draw_dsc);
        draw_dsc.src = aic_ctx->fill_src;

        lv_layer_t *layer = lv_event_get_layer(e);
        lv_draw_image(layer, &draw_dsc, &fill_area);
    }
}
