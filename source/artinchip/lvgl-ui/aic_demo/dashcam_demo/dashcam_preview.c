/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <video/artinchip_fb.h>
#include "dashcam_preview.h"
#include "dashcam_setting.h"
#include "lv_aic_recorder.h"

#ifndef LV_SYMBOL_REC
#define LV_SYMBOL_REC "\xEF\x84\x91" /* FontAwesome fa-circle */
#endif

#include "lv_aic_camera.h"
#include "aic_video_in.h"

static lv_style_t g_style_ctrl_btn;
static lv_obj_t *g_recorder_obj, *g_camera_obj, *g_rear_view;
static lv_obj_t *g_timer_label, *g_rec_dot, *g_switch_cam, *g_rec_btn;
static lv_obj_t *g_setting_screen;
/* Preview display mode.  The button cycles through them:
 *   4 cams: TILE -> cam0 -> cam1 -> cam2 -> cam3 -> TILE
 *   2 cams: TILE -> STACK -> cam0 -> cam1 -> TILE
 *   1 cam : TILE only (nothing else to switch to) */
static int g_disp_idx = LV_AIC_CAM_DISPLAY_TILE;
static int g_cam_num = 1;

static void switch_cam_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED || !g_camera_obj)
        return;
    if (g_cam_num <= 1)
        return;				/* single camera: nothing to switch to */

    if (g_disp_idx == LV_AIC_CAM_DISPLAY_TILE) {
        /* 2 cams have a second multi layout (stacked); others go to cam0 */
        g_disp_idx = (g_cam_num == 2) ? LV_AIC_CAM_DISPLAY_STACK : 0;
    } else if (g_disp_idx == LV_AIC_CAM_DISPLAY_STACK) {
        g_disp_idx = 0;
    } else {
        g_disp_idx++;
        if (g_disp_idx >= g_cam_num)
            g_disp_idx = LV_AIC_CAM_DISPLAY_TILE;
    }

    lv_aic_camera_set_display(g_camera_obj, g_disp_idx);
}

static void snapshot_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED)
        lv_aic_recorder_set_cmd(g_recorder_obj, LV_AIC_RECORDER_CMD_SNAPSHOT, NULL);
}

/* --- Frame callback: preview display + recording --- */

static s32 record_frame_cb(void *user_data, int cam_id, struct aic_vin_buf *buf, int index, int w,
                            int h, int format)
{
    (void)user_data;

    /* Forward to recorder */
    if (g_recorder_obj) {
        struct aic_recorder_frame rec_frame;
        struct mpp_frame *frame = &rec_frame.mpp_frame;
        struct timespec ts = { 0 };

        memset(&rec_frame, 0, sizeof(rec_frame));
        clock_gettime(CLOCK_MONOTONIC, &ts);
        rec_frame.dev_id = cam_id; /* which camera this frame came from */
        frame->id = index;
        frame->pts = (u64)(ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL);
        frame->buf.buf_type = MPP_DMA_BUF_FD;
        if (format == MPP_FMT_NV12 || format == MPP_FMT_NV21) {
            frame->buf.size.width = MPP_ALIGN_UP(w, 16);
            frame->buf.size.height = MPP_ALIGN_UP(h, 16);
        } else {
            frame->buf.size.width = w;
            frame->buf.size.height = h;
        }
        frame->buf.crop_en = 1;
        frame->buf.crop.x = 0;
        frame->buf.crop.y = 0;
        frame->buf.crop.width = w;
        frame->buf.crop.height = h;
        frame->buf.format = format;
        frame->buf.stride[0] = buf->stride[0] ? buf->stride[0] : frame->buf.size.width;
        frame->buf.stride[1] = buf->stride[1] ? buf->stride[1] : frame->buf.size.width;
        for (int i = 0; i < buf->nplanes; i++) {
            frame->buf.fd[i] = buf->fd[i];
            rec_frame.vaddr[i] = buf->vaddr[i];
        }
        if (lv_aic_recorder_send_frame(g_recorder_obj, &rec_frame) < 0) {
            /* recorder not ready, return buffer to DVP directly */
            return -1;
        }
    } else {
        return -1;
    }

    return 0;
}

/* recorder buffer release callback — return frame to DVP */
static s32 recorder_buf_release_cb(void *data, s32 event, void *buf)
{
    struct aic_recorder_frame *frame;
    struct aic_vin_buf vb;

    (void)data;
    if (event != AIC_RECORDER_EVENT_RELEASE_VIDEO_FRAME || !buf || !g_camera_obj)
        return -1;

    frame = (struct aic_recorder_frame *)buf;
    /* lv_aic_camera_put_frame() only looks at buf->index, but the buffer has
     * to go back to the camera it came from */
    memset(&vb, 0, sizeof(vb));
    vb.index = frame->mpp_frame.id;

    return lv_aic_camera_put_frame(g_camera_obj, frame->dev_id, &vb);
}

static void btn_settings_close_cb(void)
{
    if (g_setting_screen) {
        dashcam_preview_start();
    }
}

static void btn_settings_cb(lv_event_t *e)
{
    (void)e;
    if (g_setting_screen) {
        dashcam_setting_show(g_setting_screen);
        dashcam_preview_stop();
        dashcam_setting_intf_cb(btn_settings_close_cb);
    }
}


void dashcam_preview_set_setting_screen(lv_obj_t *setting_screen)
{
    g_setting_screen = setting_screen;
}

/*
 * dashcam_preview_create()  UI layout (1024×600)
 *
 *  ┌──────────────────────────────────────────────────────────┐
 *  │  ●                2026-06-18 14:30:25           [Setting]│
 *  ├──────────────────────────────────────────────────────────┤
 *  │                                                          │
 *  │                                                          │
 *  │                   Camera Preview                         │
 *  │                                                          │
 *  │                                                          │
 *  │                      [Switch]                            │
 *  ├──────────────────────────────────────────────────────────┤
 *  │   Preview               │     Playback                   │
 *  └──────────────────────────────────────────────────────────┘
 */
lv_obj_t *dashcam_preview_create(lv_obj_t *parent, lv_obj_t *recorder_obj)
{
    g_recorder_obj = recorder_obj;

    lv_obj_t *screen = lv_obj_create(parent);
    lv_obj_set_size(screen, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x111111), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(screen, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(screen, LV_OPA_TRANSP, 0);
    /* The default theme gives lv_obj a 2px border; drop it so the child's
     * content box starts at x=0 (otherwise a full-width child is pushed 2px
     * right and pokes past the panel). */
    lv_obj_set_style_border_width(screen, 0, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- styles ---- */
    lv_style_init(&g_style_ctrl_btn);
    lv_style_set_border_opa(&g_style_ctrl_btn, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_ctrl_btn, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_ctrl_btn, LV_OPA_TRANSP);
    lv_style_set_radius(&g_style_ctrl_btn, 6);
    lv_style_set_bg_color(&g_style_ctrl_btn, lv_color_hex(0x444444));
    lv_style_set_bg_opa(&g_style_ctrl_btn, LV_OPA_COVER);
    lv_style_set_text_color(&g_style_ctrl_btn, lv_color_hex(0xFFFFFF));

    /* No UI layer alpha tweak: the layer stays in per-pixel alpha mode (the
     * DRM/mpp_disp backend re-configures it that way on every flush), so the
     * camera widget below decides on its own where the video layer shows
     * through. Global alpha would fade the whole UI instead of punching a hole. */

    /* Full-screen camera preview.
     * bg_opa is the alpha the widget writes into the UI framebuffer: keep it
     * transparent - that is the "hole" the DE blends the video layer through.
     * COVER would paint an opaque 0x606060 rect over the video. */
    g_camera_obj = lv_aic_camera_create(screen);
    lv_obj_set_pos(g_camera_obj, 0, 32);
    /* Track the parent's content box instead of a fixed 1024: every tiled
     * camera rect must stay inside the scanout.  The kernel clips an
     * out-of-bounds plane dst and rescales its src per rect; the per-rect
     * integer rounding then makes the DE layer's scaling ratios inconsistent
     * and the atomic commit fails with -EINVAL. */
    lv_obj_set_size(g_camera_obj, lv_pct(100), 522);
    lv_obj_set_style_bg_color(g_camera_obj, lv_color_hex(0x606060), 0);
    lv_obj_set_style_bg_opa(g_camera_obj, LV_OPA_TRANSP, 0);
    struct dashcam_config *cfg = dashcam_setting_get_config();
    lv_aic_camera_set_vin_type(g_camera_obj,
        (cfg && cfg->vin_type) ? LV_AIC_CAM_VIN_CSI : LV_AIC_CAM_VIN_DVP);
    lv_aic_camera_set_format(g_camera_obj,
        (cfg && cfg->vin_type) ? LV_AIC_CAMERA_FORMAT_NV16 : LV_AIC_CAMERA_FORMAT_NV12);
    if (cfg && cfg->video_width > 0)
        lv_aic_camera_set_sensor_fmt(g_camera_obj, cfg->video_width, cfg->video_height);
    g_cam_num = cfg ? cfg->cam_num : 1;
    if (cfg && cfg->vin_type)
        g_cam_num = 1;
    if (g_cam_num < 1)
        g_cam_num = 1;
    if (g_cam_num > 4)
        g_cam_num = 4;
    lv_aic_camera_set_cam_num(g_camera_obj, g_cam_num);
    g_disp_idx = LV_AIC_CAM_DISPLAY_TILE;	/* multi by default */
    lv_aic_camera_open(g_camera_obj);
    lv_aic_camera_set_frame_callback(g_camera_obj, record_frame_cb, NULL);
    lv_aic_camera_start(g_camera_obj);

    /* wire recorder buffer release → QBUF back to DVP */
    lv_aic_recorder_set_buf_callback(g_recorder_obj, recorder_buf_release_cb, NULL);

    /* Recorder overlay (PIP, front/rear camera swap) */
    lv_obj_set_pos(g_recorder_obj, 0, 0);
    lv_obj_set_size(g_recorder_obj, lv_pct(100), lv_pct(85));

    g_rear_view = lv_aic_recorder_add_camera(g_recorder_obj, LV_AIC_RECORDER_CAM_REAR, 200, 112);
    lv_aic_recorder_set_pip_position(g_recorder_obj, LV_AIC_RECORDER_PIP_TOP_RIGHT);

    /* Top left: recording red dot indicator (blinking) */
    g_rec_dot = lv_obj_create(screen);
    lv_obj_set_style_opa(g_rec_dot, LV_OPA_COVER, 0);
    lv_obj_set_size(g_rec_dot, 16, 16);
    lv_obj_set_pos(g_rec_dot, 15, 12);
    lv_obj_set_style_bg_color(g_rec_dot, lv_color_hex(0xFF0000), 0);
    lv_obj_set_style_bg_opa(g_rec_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(g_rec_dot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_rec_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_flag(g_rec_dot, LV_OBJ_FLAG_HIDDEN);

    /* Top center: date & time */
    g_timer_label = lv_label_create(screen);
    lv_obj_set_style_opa(g_timer_label, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(g_timer_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(g_timer_label, &lv_font_montserrat_14, 0);
    lv_label_set_text(g_timer_label, "2026-01-01 00:00:00");
    lv_obj_align(g_timer_label, LV_ALIGN_TOP_MID, 0, 10);

    /* Top right: settings button */
    lv_obj_t *btn_settings = lv_btn_create(screen);
    lv_obj_set_size(btn_settings, 32, 32);
    lv_obj_align(btn_settings, LV_ALIGN_TOP_RIGHT, -10, 5);
    lv_obj_add_style(btn_settings, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(btn_settings, btn_settings_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *stl = lv_label_create(btn_settings);
    lv_label_set_text(stl, LV_SYMBOL_SETTINGS);
    lv_obj_center(stl);

    /* Bottom center: front/rear camera switch */
    g_switch_cam = lv_btn_create(screen);
    lv_obj_set_size(g_switch_cam, 48, 48);
    lv_obj_align(g_switch_cam, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_bg_color(g_switch_cam, lv_color_hex(0x667eea), 0);
    lv_obj_set_style_bg_opa(g_switch_cam, LV_OPA_40, 0);
    lv_obj_set_style_border_opa(g_switch_cam, LV_OPA_TRANSP, 0);
    /* the light default theme puts a grey shadow on every button, which looks
     * like a border on these small round ones */
    lv_obj_set_style_shadow_opa(g_switch_cam, LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_opa(g_switch_cam, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_switch_cam, 24, 0);
    lv_obj_add_event_cb(g_switch_cam, switch_cam_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sw_label = lv_label_create(g_switch_cam);
    lv_label_set_text(sw_label, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_color(sw_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(sw_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_opa(sw_label, LV_OPA_TRANSP, 0);
    lv_obj_center(sw_label);

    /* Bottom right: snapshot button (red circle, tap to capture a picture) */
    g_rec_btn = lv_btn_create(screen);
    lv_obj_set_size(g_rec_btn, 36, 36);
    lv_obj_align(g_rec_btn, LV_ALIGN_BOTTOM_RIGHT, -20, -10);
    lv_obj_set_style_bg_color(g_rec_btn, lv_color_hex(0xFF3333), 0);
    lv_obj_set_style_bg_opa(g_rec_btn, LV_OPA_60, 0);
    lv_obj_set_style_border_opa(g_rec_btn, LV_OPA_TRANSP, 0);
    /* same as the switch button: kill the theme's button shadow */
    lv_obj_set_style_shadow_opa(g_rec_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_opa(g_rec_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_rec_btn, 18, 0);
    lv_obj_add_event_cb(g_rec_btn, snapshot_cb, LV_EVENT_CLICKED, NULL);


    return screen;
}

lv_obj_t *dashcam_preview_get_recorder(lv_obj_t *s)
{
    (void)s;
    return g_recorder_obj;
}

void dashcam_preview_update_time(lv_obj_t *s, const char *str)
{
    (void)s;
    lv_label_set_text(g_timer_label, str);
}

void dashcam_preview_set_recording(lv_obj_t *s, int rec)
{
    (void)s;
    if (rec) {
        lv_obj_clear_flag(g_rec_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(g_rec_btn, lv_color_hex(0xFF4444), 0);
        lv_obj_set_style_bg_opa(g_rec_btn, LV_OPA_60, 0);
    } else {
        lv_obj_add_flag(g_rec_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(g_rec_btn, lv_color_hex(0xFF3333), 0);
        lv_obj_set_style_bg_opa(g_rec_btn, LV_OPA_60, 0);
    }
}

int dashcam_preview_start(void)
{
    if (!g_camera_obj)
        return -1;

    return lv_aic_camera_display_start(g_camera_obj);
}

int dashcam_preview_stop(void)
{
    if (!g_camera_obj)
        return -1;

    return lv_aic_camera_display_stop(g_camera_obj);
}
