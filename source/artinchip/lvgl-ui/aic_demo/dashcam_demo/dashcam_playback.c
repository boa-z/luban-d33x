/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * SPDX-License-Identifier: Apache-2.0
 *
 * Dashcam playback screen — browse & play recorded videos.
 * Layout: top bar + video area (left) + file list (right) + control bar (bottom)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include "dashcam_playback.h"
#include "dashcam_setting.h"
#include "dashcam_engine.h"
#include "lvgl/lvgl.h"
#if LVGL_VERSION_MAJOR == 9
#include "lv_aic_player.h"
#include "lv_aic_thumbnail.h"
#include "aic_player.h"
#endif

#define PLAYBACK_FILE_MAX  256
#define PLAYBACK_PATH_LEN  256
#define PLAYBACK_THUMBNAIL_WIDTH 200
#define PLAYBACK_THUMBNAIL_HEIGHT 110
#define PLAYBACK_PAGE_SIZE 12

enum { PS_STOPPED, PS_PLAYING, PS_PAUSED };
enum { LIST_VIDEO, LIST_EVT, LIST_PIC };

static struct dashcam_engine *g_engine;
static lv_obj_t *g_player_obj, *g_play_btn_label, *g_file_list;
static char g_cur_file[256];
static lv_obj_t *g_progress_bar, *g_progress_knob;
static lv_timer_t *g_progress_timer;
static int g_play_state;
static s64 g_total_duration;
static bool g_total_fetched;
static bool g_seek_dragging;
static bool g_list_swiped;
static int32_t g_list_press_y;
static bool g_swipe_seeking;
static bool g_swipe_moved;
static int32_t g_swipe_start_x;
static s64 g_swipe_start_time;
static s64 g_swipe_seek_time;
static struct aic_recorder_record g_records[PLAYBACK_FILE_MAX];
static struct aic_recorder_picture g_pictures[PLAYBACK_FILE_MAX];
static int g_record_count;
static int g_list_mode = LIST_VIDEO;
static void rebuild_file_list_ui(void);
static int g_current_page;
static lv_obj_t *g_btn_video, *g_btn_evt, *g_btn_pic;
static lv_obj_t *g_pic_view;

static lv_style_t g_style_ctrl_btn, g_style_list_item, g_style_thumb;
static lv_style_t g_style_ts, g_style_dur, g_style_active, g_style_cam_toggle;
static lv_obj_t *g_calendar, *g_date_label, *g_cal_hdr, *g_arr_label;
static int g_sel_year, g_sel_month, g_sel_day;
static lv_obj_t *g_setting_screen;
static char g_pic_src[PLAYBACK_PATH_LEN + 3];
/* Camera (channel) filter for the file list.  The left panel shows one button
 * per channel (Front/Rear/Left/Right); with a single camera it stays 0. */
static int g_sel_chn = 0;
static lv_obj_t *g_cam_btns[4];

/* ---- helpers ---- */

static int parse_filename_time(const char *filename, int *y, int *m, int *d, int *hh, int *mm,
                               int *ss)
{
    /* filename format: YYYYMMDD_HHMMSS.xxx */
    const char *base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    if (strlen(base) < 15)
        return -1;

    char buf[8] = {0};
    snprintf(buf, 5, "%s", base);
    *y = atoi(buf);
    snprintf(buf, 3, "%s", base + 4);
    *m = atoi(buf);
    snprintf(buf, 3, "%s", base + 6);
    *d = atoi(buf);
    snprintf(buf, 3, "%s", base + 9);
    *hh = atoi(buf);
    snprintf(buf, 3, "%s", base + 11);
    *mm = atoi(buf);
    snprintf(buf, 3, "%s", base + 13);
    *ss = atoi(buf);
    return 0;
}

static void parse_timestamp(const char *filename, char *out, int out_len)
{
    int y, m, d, hh, mm, ss;
    if (parse_filename_time(filename, &y, &m, &d, &hh, &mm, &ss) == 0) {
        snprintf(out, out_len, "%02d:%02d:%02d", hh, mm, ss);
    } else {
        const char *base = strrchr(filename, '/');
        base = base ? base + 1 : filename;
        snprintf(out, out_len, "%.*s", out_len - 1, base);
    }
}

static void fmt_duration(int seconds, char *buf, int len)
{
    int m = seconds / 60, s = seconds % 60;
    snprintf(buf, len, "%d:%02d", m, s);
}

static void fmt_size(int64_t bytes, char *buf, int len)
{
    if (bytes > 1024 * 1024)
        snprintf(buf, len, "%lld MB", (long long)(bytes / (1024 * 1024)));
    else if (bytes > 1024)
        snprintf(buf, len, "%lld KB", (long long)(bytes / 1024));
    else
        snprintf(buf, len, "%lld B", (long long)bytes);
}

/* ---- date picker ---- */

static void calendar_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED) {
        return;
    }

    lv_calendar_date_t d = {0};
    lv_calendar_get_pressed_date(g_calendar, &d);
    if (d.day) { /* only on date click, not dropdown nav */
        char buf[32];
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d", d.year, d.month, d.day);
        lv_label_set_text(g_date_label, buf);
        g_sel_year = d.year;
        g_sel_month = d.month;
        g_sel_day = d.day;
        lv_calendar_set_today_date(g_calendar, d.year, d.month, d.day);
        lv_dropdown_set_selected(lv_obj_get_child(g_cal_hdr, 0), 2035 - d.year);
        lv_dropdown_set_selected(lv_obj_get_child(g_cal_hdr, 1), d.month - 1);
        dashcam_playback_filter_by_date(NULL, d.year, d.month, d.day);
        LV_LOG_INFO("year:%d, mon:%d, data:%d.", d.year, d.month, d.day);
    }
}

static void date_btn_cb(lv_event_t *e)
{
    (void)e;
    if (lv_obj_has_flag(g_calendar, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_clear_flag(g_calendar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_calendar);
        lv_label_set_text(g_arr_label, LV_SYMBOL_UP);
    } else {
        lv_obj_add_flag(g_calendar, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g_arr_label, LV_SYMBOL_DOWN);
    }
}

/* ---- list mode toggle (Video / Evt / Pic) ---- */

static void update_toggle_styles(void)
{
    lv_obj_set_style_bg_color(g_btn_video,
                              lv_color_hex(g_list_mode == LIST_VIDEO ? 0x8b5cf6 : 0x2a2a2a), 0);
    lv_obj_set_style_bg_color(g_btn_evt,
                              lv_color_hex(g_list_mode == LIST_EVT ? 0x8b5cf6 : 0x2a2a2a), 0);
    lv_obj_set_style_bg_color(g_btn_pic,
                              lv_color_hex(g_list_mode == LIST_PIC ? 0x8b5cf6 : 0x2a2a2a), 0);
}

static void toggle_list_mode(int mode)
{
    if (g_list_mode == mode)
        return;

    /* Switching the list contents always drops playback: the player sits on
     * top of the list and consumes its touches, so leaving it visible would
     * make the list impossible to scroll or click. */
    if (g_play_state != PS_STOPPED) {
        lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_STOP, NULL);
        g_play_state = PS_STOPPED;
        lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
        lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
    }
    if (g_progress_timer)
        lv_timer_pause(g_progress_timer);
    lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);

    g_list_mode = mode;
    g_cur_file[0] = '\0';
    g_current_page = 0;
    update_toggle_styles();

    if (mode == LIST_PIC) {
        lv_obj_clear_flag(g_pic_view, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_image_set_src(g_pic_view, NULL);
        lv_obj_add_flag(g_pic_view, LV_OBJ_FLAG_HIDDEN);
    }

    dashcam_playback_refresh_file_list(NULL);
}

static void btn_video_cb(lv_event_t *e)
{
    (void)e;
    toggle_list_mode(LIST_VIDEO);
}
static void btn_evt_cb(lv_event_t *e)
{
    (void)e;
    toggle_list_mode(LIST_EVT);
}
static void btn_pic_cb(lv_event_t *e)
{
    (void)e;
    toggle_list_mode(LIST_PIC);
}

/* camera (channel) button: show only that camera's files in the list */
static void cam_btn_cb(lv_event_t *e)
{
    int chn = (int)(intptr_t)lv_event_get_user_data(e);
    int i;

    if (lv_event_get_code(e) != LV_EVENT_CLICKED)
        return;

    g_sel_chn = chn;
    for (i = 0; i < 4; i++) {
        if (g_cam_btns[i])
            lv_obj_set_style_bg_color(g_cam_btns[i],
                                      lv_color_hex(i == chn ? 0x8b5cf6 : 0x2a2a2a), 0);
    }

    dashcam_playback_refresh_file_list(NULL);
}

/* ---- playback control ---- */

static void knob_move_to(int pct)
{
    if (!g_progress_knob)
        return;
    int bar_w = lv_obj_get_width(g_progress_bar);
    int bar_h = lv_obj_get_height(g_progress_bar);
    int knob_sz = lv_obj_get_width(g_progress_knob);
    int x = lv_obj_get_x(g_progress_bar) + (bar_w * pct / 100) - knob_sz / 2;
    int y = lv_obj_get_y(g_progress_bar) + (bar_h - knob_sz) / 2;
    lv_obj_set_pos(g_progress_knob, x, y);
}

static void update_progress_ui(int pct)
{
    if (pct < 0)
        pct = 0;
    if (pct > 100)
        pct = 100;
    lv_bar_set_value(g_progress_bar, pct, LV_ANIM_OFF);
    knob_move_to(pct);
}

static void progress_timer_cb(lv_timer_t *t)
{
    (void)t;
    u64 play_time = 0;
    lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_GET_PLAY_TIME, &play_time);

    if (!g_total_fetched) {
        struct av_media_info info = {0};
        lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_GET_MEDIA_INFO, &info);
        /* Right after start the media info may not be ready yet; keep retrying
         * until a valid duration is returned, otherwise the bar stays at 0. */
        if (info.duration > 0) {
            g_total_duration = info.duration;
            g_total_fetched = true;
        }
    }

    if (g_total_duration > 0)
        update_progress_ui((int)(play_time * 100 / g_total_duration));
}

static void knob_seek_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    int bar_x = lv_obj_get_x(g_progress_bar);
    int bar_w = lv_obj_get_width(g_progress_bar);

    if (code == LV_EVENT_PRESSING) {
        g_seek_dragging = true;
        if (g_progress_timer)
            lv_timer_pause(g_progress_timer);
    }
    if (g_seek_dragging && (code == LV_EVENT_PRESSING || code == LV_EVENT_PRESSED) && indev) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int pct = (p.x - bar_x) * 100 / bar_w;
        if (pct < 0)
            pct = 0;
        if (pct > 100)
            pct = 100;
        lv_bar_set_value(g_progress_bar, pct, LV_ANIM_OFF);
        knob_move_to(pct);
    }
    if (code == LV_EVENT_RELEASED && g_seek_dragging) {
        g_seek_dragging = false;
        if (g_total_duration > 0) {
            int val = lv_bar_get_value(g_progress_bar);
            u64 seek_us = (u64)((s64)val * g_total_duration / 100);
            lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_SET_PLAY_TIME, &seek_us);
        }
        if (g_progress_timer)
            lv_timer_resume(g_progress_timer);
    }
}

static void play_file(const char *path)
{
    if (!g_player_obj || !path)
        return;

    if (lv_aic_player_set_src(g_player_obj, path) != LV_RES_OK) {
        /* Keep the player hidden: a broken recording must not be left above
         * the list, where it would swallow every touch. */
        LV_LOG_ERROR("failed to open %s", path);
        lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);
        if (g_progress_timer)
            lv_timer_pause(g_progress_timer);
        g_play_state = PS_STOPPED;
        lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
        lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
        return;
    }

    lv_obj_clear_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_player_obj);
    lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_START, NULL);
    g_play_state = PS_PLAYING;
    lv_label_set_text(g_play_btn_label, LV_SYMBOL_PAUSE " Pause");
    lv_obj_move_foreground(g_progress_bar);
    lv_obj_move_foreground(g_progress_knob);
    const char *fn = strrchr(path, '/');
    fn = fn ? fn + 1 : path;

    snprintf(g_cur_file, sizeof(g_cur_file), "%s", fn);
    lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
    g_total_duration = 0;
    g_total_fetched = false;
    if (!g_progress_timer)
        g_progress_timer = lv_timer_create(progress_timer_cb, 100, NULL);
    lv_timer_resume(g_progress_timer);
}

/* ---- video area gestures: drag to seek, tap to pause/resume ---- */

static void toggle_play_pause(void)
{
    if (!g_player_obj)
        return;
    if (g_play_state == PS_STOPPED && g_record_count > 0) {
        play_file(g_records[0].file_path);
    } else if (g_play_state == PS_PLAYING) {
        lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_PAUSE, NULL);
        g_play_state = PS_PAUSED;
        lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
    } else if (g_play_state == PS_PAUSED) {
        lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_RESUME, NULL);
        g_play_state = PS_PLAYING;
        lv_label_set_text(g_play_btn_label, LV_SYMBOL_PAUSE " Pause");
    }
}

#define SWIPE_SEEK_THRESHOLD 20 /* px */

/*
 * The whole player width maps onto the whole clip: dragging left seeks back,
 * dragging right seeks forward.  Only the progress bar is updated during the
 * drag; the actual seek is issued once on release, since seeking the video
 * layer re-decodes the stream and doing that for every touch sample stutters.
 * A tap that never crosses the drag threshold toggles playback instead.
 */
static void player_gesture_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t p;
    int32_t dx;
    int width;

    switch (code) {
    case LV_EVENT_PRESSED:
        g_swipe_seeking = false;
        g_swipe_moved = false;
        if (indev) {
            lv_indev_get_point(indev, &p);
            g_swipe_start_x = p.x;
        }
        break;

    case LV_EVENT_PRESSING:
        if (!indev)
            break;

        lv_indev_get_point(indev, &p);
        dx = p.x - g_swipe_start_x;

        if (!g_swipe_seeking) {
            if (LV_ABS(dx) < SWIPE_SEEK_THRESHOLD)
                break;
            g_swipe_moved = true;

            if (g_play_state == PS_STOPPED || g_total_duration <= 0)
                break;

            /* Anchor the seek where the drag was recognized so that the
             * position does not jump by the threshold distance. */
            u64 play_time = 0;
            lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_GET_PLAY_TIME, &play_time);
            g_swipe_start_time = (s64)play_time;
            g_swipe_seeking = true;
            if (g_progress_timer)
                lv_timer_pause(g_progress_timer);
        }

        width = lv_obj_get_width(g_player_obj);
        if (width <= 0)
            break;

        g_swipe_seek_time = g_swipe_start_time +
                            (s64)dx * g_total_duration / width;
        if (g_swipe_seek_time < 0)
            g_swipe_seek_time = 0;
        else if (g_swipe_seek_time > g_total_duration)
            g_swipe_seek_time = g_total_duration;

        update_progress_ui((int)(g_swipe_seek_time * 100 / g_total_duration));
        break;

    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (g_swipe_seeking) {
            g_swipe_seeking = false;
            lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_SET_PLAY_TIME,
                                  &g_swipe_seek_time);
            if (g_progress_timer)
                lv_timer_resume(g_progress_timer);
        } else if (code == LV_EVENT_RELEASED && !g_swipe_moved &&
                   g_play_state != PS_STOPPED) {
            toggle_play_pause();
        }
        break;

    default:
        break;
    }
}

/* ---- file list ---- */

static void file_btn_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    int idx = (int)(intptr_t)lv_obj_get_user_data(btn);
    if (idx >= g_record_count)
        return;

    /* A swipe that turned the page must not also open the file: at the top of
     * the list LVGL sees no scroll, so it would still report a click. */
    if (g_list_swiped) {
        g_list_swiped = false;
        return;
    }

    /* While the player covers the list, a tap on the video area must not fall
     * through and restart playback. */
    if (!lv_obj_has_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN))
        return;

    /* highlight active item */
    for (int i = 0; i < lv_obj_get_child_cnt(g_file_list); i++) {
        lv_obj_t *child = lv_obj_get_child(g_file_list, i);
        lv_obj_remove_style(child, &g_style_active, 0);
    }
    lv_obj_add_style(btn, &g_style_active, 0);

    if (g_list_mode == LIST_PIC) {
        snprintf(g_pic_src, sizeof(g_pic_src), "L:%s", g_pictures[idx].file_path);
        lv_obj_clear_flag(g_pic_view, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_pic_view);
        lv_image_set_src(g_pic_view, g_pic_src);
        return;
    }

    play_file(g_records[idx].file_path);
}

#define LIST_SWIPE_THRESHOLD 40 /* px */

/*
 * The list cannot scroll past its top, so a downward swipe on the first row
 * produces no SCROLL event at all and the old "scroll_y < 0" check could
 * never fire.  Track the finger on the cards instead: swipe up = next page,
 * swipe down = previous page, decided on release.
 */
static void file_list_gesture_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t p;
    int32_t dy;
    int total_pages = (g_record_count + PLAYBACK_PAGE_SIZE - 1) / PLAYBACK_PAGE_SIZE;

    switch (code) {
    case LV_EVENT_PRESSED:
        g_list_swiped = false;
        if (indev) {
            lv_indev_get_point(indev, &p);
            g_list_press_y = p.y;
        }
        break;

    case LV_EVENT_PRESSING:
        if (!indev)
            break;
        lv_indev_get_point(indev, &p);
        if (LV_ABS(p.y - g_list_press_y) > LIST_SWIPE_THRESHOLD)
            g_list_swiped = true;
        break;

    case LV_EVENT_RELEASED:
        if (!indev || !g_list_swiped)
            break;

        lv_indev_get_point(indev, &p);
        dy = p.y - g_list_press_y;
        if (dy <= -LIST_SWIPE_THRESHOLD && g_current_page < total_pages - 1) {
            g_current_page++;
            rebuild_file_list_ui();
        } else if (dy >= LIST_SWIPE_THRESHOLD && g_current_page > 0) {
            g_current_page--;
            rebuild_file_list_ui();
        }
        break;

    default:
        break;
    }
}

static void rebuild_file_list_ui(void)
{
    int page_size = PLAYBACK_PAGE_SIZE;
    int total_pages = (g_record_count + page_size - 1) / page_size;
    int page_start = g_current_page * page_size;
    int page_end = page_start + page_size;
    uint32_t t0;

    if (page_end > g_record_count)
        page_end = g_record_count;
    if (g_current_page >= total_pages)
        g_current_page = total_pages - 1;
    if (g_current_page < 0)
        g_current_page = 0;

    lv_obj_clean(g_file_list);
    if (g_record_count == 0) {
        lv_obj_t *h = lv_label_create(g_file_list);
        lv_obj_set_style_text_color(h, lv_color_hex(0x666666), 0);
        lv_label_set_text(h, "No files");
        lv_obj_center(h);
        return;
    }

    for (int i = page_start; i < page_end; i++) {
        /* card: vertical layout, thumbnail on top, info below */
        lv_obj_t *card = lv_obj_create(g_file_list);
        lv_obj_set_size(card, 214, 150);
        lv_obj_add_style(card, &g_style_list_item, 0);
        lv_obj_set_style_pad_all(card, 4, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_user_data(card, (void *)(intptr_t)i);
        lv_obj_add_event_cb(card, file_btn_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(card, file_list_gesture_cb, LV_EVENT_ALL, NULL);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        /* thumbnail — lv_image, loaded on-demand via aic_thumbnail */
        lv_obj_t *thumb_img = lv_image_create(card);
        lv_obj_set_size(thumb_img, PLAYBACK_THUMBNAIL_WIDTH, PLAYBACK_THUMBNAIL_HEIGHT);
        lv_obj_set_style_bg_color(thumb_img, lv_color_hex(0x2a2a3a), 0);
        lv_obj_set_style_bg_opa(thumb_img, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(thumb_img, 4, 0);
        lv_image_set_inner_align(thumb_img, LV_IMAGE_ALIGN_STRETCH);

        /* info bar: time + duration in one row */
        lv_obj_t *info = lv_obj_create(card);
        lv_obj_set_size(info, 200, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(info, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_opa(info, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_all(info, 0, 0);
        lv_obj_set_style_margin_top(info, 4, 0);
        lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(info, 6, 0);
        lv_obj_clear_flag(info, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        if (g_list_mode == LIST_PIC) {
            struct aic_recorder_picture *p = &g_pictures[i];
            lv_obj_t *ti = lv_label_create(thumb_img);
            lv_obj_center(ti);
            lv_label_set_text(ti, LV_SYMBOL_IMAGE);

            char ts[16] = "--";
            int y, m, d, hh, mm, ss;
            if (parse_filename_time(p->file_path, &y, &m, &d, &hh, &mm, &ss) == 0)
                snprintf(ts, sizeof(ts), "%02d:%02d:%02d", hh, mm, ss);
            lv_obj_t *l1 = lv_label_create(info);
            lv_label_set_text(l1, ts);
            lv_obj_add_style(l1, &g_style_ts, 0);
            lv_obj_set_style_text_font(l1, &lv_font_montserrat_14, 0);

            char sz[64];
            fmt_size(p->file_size, sz, sizeof(sz));
            lv_obj_t *l2 = lv_label_create(info);
            lv_label_set_text(l2, sz);
            lv_obj_add_style(l2, &g_style_dur, 0);
            lv_obj_set_style_text_font(l2, &lv_font_montserrat_14, 0);
        } else if (g_list_mode == LIST_EVT) {
            struct aic_recorder_record *r = &g_records[i];
            lv_obj_t *ti = lv_label_create(thumb_img);
            lv_obj_center(ti);
            lv_label_set_text(ti, LV_SYMBOL_WARNING);

            int y, m, d, hh, mm, ss;
            if (parse_filename_time(r->file_path, &y, &m, &d, &hh, &mm, &ss) == 0) {
                char buf[32];
                snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
                lv_obj_t *l1 = lv_label_create(info);
                lv_label_set_text(l1, buf);
                lv_obj_add_style(l1, &g_style_ts, 0);
                lv_obj_set_style_text_font(l1, &lv_font_montserrat_14, 0);

                char dur[16];
                fmt_duration(r->duration, dur, sizeof(dur));
                snprintf(buf, sizeof(buf), "%02d:%02d:%02d  %s", hh, mm, ss, dur);
                lv_obj_t *l2 = lv_label_create(info);
                lv_label_set_text(l2, buf);
                lv_obj_add_style(l2, &g_style_ts, 0);
                lv_obj_set_style_text_font(l2, &lv_font_montserrat_14, 0);
            }
        } else {
            struct aic_recorder_record *r = &g_records[i];
            lv_obj_t *ti = lv_label_create(thumb_img);
            lv_obj_center(ti);
            lv_label_set_text(ti, LV_SYMBOL_VIDEO);

            char ts[32];
            parse_timestamp(r->file_path, ts, sizeof(ts));
            lv_obj_t *tsl = lv_label_create(info);
            lv_label_set_text(tsl, ts);
            lv_obj_add_style(tsl, &g_style_ts, 0);
            lv_obj_set_style_text_font(tsl, &lv_font_montserrat_14, 0);

            char dur[16];
            fmt_duration(r->duration, dur, sizeof(dur));
            lv_obj_t *dl = lv_label_create(info);
            lv_label_set_text(dl, dur);
            lv_obj_add_style(dl, &g_style_dur, 0);
            lv_obj_set_style_text_font(dl, &lv_font_montserrat_14, 0);
        }
    }

    /* every page starts at the top */
    lv_obj_scroll_to_y(g_file_list, 0, LV_ANIM_OFF);

    t0 = lv_tick_get();
    /* load thumbnails */
    if (g_list_mode == LIST_PIC) {
        for (int i = page_start; i < page_end && i < g_record_count; i++) {
            lv_obj_t *card = lv_obj_get_child(g_file_list, i - page_start);
            if (!card)
                continue;

            lv_aic_thumbnail_load_sync(lv_obj_get_child(card, 0),
                                       g_pictures[i].file_path,
                                       PLAYBACK_THUMBNAIL_WIDTH,
                                       PLAYBACK_THUMBNAIL_HEIGHT);
        }
    } else {
        for (int i = page_start; i < page_end && i < g_record_count; i++) {
            lv_obj_t *card = lv_obj_get_child(g_file_list, i - page_start);
            if (!card)
                continue;
            lv_aic_thumbnail_load_sync(lv_obj_get_child(card, 0),
                                      g_records[i].file_path,
                                      PLAYBACK_THUMBNAIL_WIDTH,
                                      PLAYBACK_THUMBNAIL_HEIGHT);
        }
    }
    LV_LOG_USER("rebuild done: %dms, count:%d, page=%d/%d, range=[%d,%d)",
                  lv_tick_get() - t0, g_record_count, g_current_page + 1,
                 total_pages, page_start, page_end);
}

static int do_refresh(void)
{
    if (!g_engine)
        return 0;

    int count;
    if (g_list_mode == LIST_PIC) {
        count = dashcam_engine_get_picture_by_date(g_engine, g_sel_year, g_sel_month, g_sel_day,
                                                   g_pictures, PLAYBACK_FILE_MAX, g_sel_chn);
        g_record_count = count;
    } else if (g_list_mode == LIST_EVT) {
        count = dashcam_engine_get_locked_list(g_engine, g_records, PLAYBACK_FILE_MAX,
                                               g_sel_chn);
        g_record_count = count;
    } else {
        count = dashcam_engine_get_record_by_date(g_engine, g_sel_year, g_sel_month, g_sel_day,
                                                  g_records, PLAYBACK_FILE_MAX, g_sel_chn);
        int kept = 0;
        for (int i = 0; i < count; i++) {
            if (access(g_records[i].file_path, F_OK) == 0)
                g_records[kept++] = g_records[i];
        }
        g_record_count = kept;
    }

    LV_LOG_INFO("filter: mode:%d, %04d-%02d-%02d, count:%d", g_list_mode, g_sel_year, g_sel_month,
                g_sel_day, g_record_count);
    return g_record_count;
}

void dashcam_playback_refresh_file_list(lv_obj_t *screen)
{
    (void)screen;
    do_refresh();
    rebuild_file_list_ui();
}

void dashcam_playback_filter_by_date(lv_obj_t *screen, int year, int month, int day)
{
    (void)screen;
    g_sel_year = year;
    g_sel_month = month;
    g_sel_day = day;
    do_refresh();
    rebuild_file_list_ui();
}

void dashcam_playback_stop(void)
{
    if (!g_player_obj)
        return;
    if (g_list_mode == LIST_PIC) {
        lv_image_set_src(g_pic_view, NULL);
        lv_obj_add_flag(g_pic_view, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (g_play_state != PS_STOPPED) {
            lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_STOP, NULL);
            lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);
            g_play_state = PS_STOPPED;
            lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
            lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
            if (g_progress_timer)
                lv_timer_pause(g_progress_timer);
        }
    }
}

/* ---- control buttons ---- */

static void btn_play_pause_cb(lv_event_t *e)
{
    (void)e;
    toggle_play_pause();
}

static void btn_stop_cb(lv_event_t *e)
{
    (void)e;
    if (!g_player_obj)
        return;
    if (g_list_mode == LIST_PIC) {
        lv_image_set_src(g_pic_view, NULL);
        lv_obj_add_flag(g_pic_view, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_STOP, NULL);
        lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);
        g_play_state = PS_STOPPED;
        lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
        lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
        if (g_progress_timer)
            lv_timer_pause(g_progress_timer);
    }
}

static void btn_prev_cb(lv_event_t *e)
{
    (void)e;
    if (!g_record_count)
        return;
    for (int i = 0; i < g_record_count; i++) {
        if (strstr(g_records[i].file_path, g_cur_file)) {
            int prev = (i - 1 + g_record_count) % g_record_count;
            play_file(g_records[prev].file_path);
            return;
        }
    }
    play_file(g_records[0].file_path);
}

static void btn_next_cb(lv_event_t *e)
{
    (void)e;
    if (!g_record_count)
        return;
    for (int i = 0; i < g_record_count; i++) {
        if (strstr(g_records[i].file_path, g_cur_file)) {
            int next = (i + 1) % g_record_count;
            play_file(g_records[next].file_path);
            return;
        }
    }
    play_file(g_records[0].file_path);
}

static void btn_delete_cb(lv_event_t *e)
{
    (void)e;
    if (!g_record_count || !g_engine)
        return;
    for (int i = 0; i < g_record_count; i++) {
        const char *fn = strrchr(g_records[i].file_path, '/');
        fn = fn ? fn + 1 : g_records[i].file_path;
        if (strncmp(fn, g_cur_file, sizeof(g_cur_file)) == 0) {
            lv_aic_player_set_cmd(g_player_obj, LV_AIC_PLAYER_CMD_STOP, NULL);
            lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);
            g_play_state = PS_STOPPED;
            lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
            remove(g_records[i].file_path);
            g_cur_file[0] = '\0';
            dashcam_playback_refresh_file_list(NULL);
            return;
        }
    }
}

static void btn_lock_cb(lv_event_t *e)
{
    (void)e;
    if (!g_record_count || !g_engine || g_list_mode == LIST_PIC || g_cur_file[0] == '\0')
        return;
    for (int i = 0; i < g_record_count; i++) {
        const char *fn = strrchr(g_records[i].file_path, '/');
        fn = fn ? fn + 1 : g_records[i].file_path;
        if (strncmp(fn, g_cur_file, sizeof(g_cur_file)) != 0)
            continue;
        if (g_records[i].locked) {
            LV_LOG_USER("record already locked: %s", g_records[i].file_path);
            return;
        }
        if (dashcam_engine_set_lock_file(g_engine, g_records[i].file_path, 1) != 0)
            return;
        g_records[i].locked = 1;
        return;
    }
}

static void btn_settings_cb(lv_event_t *e)
{
    (void)e;
    if (g_setting_screen)
        dashcam_setting_show(g_setting_screen);
}

void dashcam_playback_set_setting_screen(lv_obj_t *setting_screen)
{
    g_setting_screen = setting_screen;
}

void dashcam_playback_update_date(void)
{
    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    char ds[32];
    strftime(ds, sizeof(ds), "%Y-%m-%d", lt);
    lv_label_set_text(g_date_label, ds);
    g_sel_year = lt->tm_year + 1900;
    g_sel_month = lt->tm_mon + 1;
    g_sel_day = lt->tm_mday;
    lv_calendar_set_today_date(g_calendar, g_sel_year, g_sel_month, g_sel_day);
    lv_calendar_set_showed_date(g_calendar, g_sel_year, g_sel_month);
}

/* ---- create UI ---- */

/*
 * One button per camera channel, driven by the configured camera count:
 *   1 cam  : no buttons (that single channel is always shown)
 *   2 cams : Front / Rear
 *   4 cams : Front / Rear / Left / Right   -> channels 0/1/2/3
 * Clicking one filters the list to that channel.
 */
static void dashcam_create_cam_buttons(lv_obj_t *cam_panel)
{
    static const char *cam_names[4] = { "Front", "Rear", "Left", "Right" };
    struct dashcam_config *cfg = dashcam_setting_get_config();
    int cam_num = cfg ? cfg->cam_num : 1;
    int n = (cam_num >= 4) ? 4 : ((cam_num == 2) ? 2 : 0);
    int i;

    memset(g_cam_btns, 0, sizeof(g_cam_btns));
    g_sel_chn = 0;				/* always start on channel 0 */

    if (n == 0)
        lv_obj_add_flag(cam_panel, LV_OBJ_FLAG_HIDDEN);

    for (i = 0; i < n; i++) {
        lv_obj_t *b = lv_btn_create(cam_panel);
        lv_obj_t *l;

        lv_obj_set_size(b, 72, 36);
        lv_obj_set_style_bg_color(b, lv_color_hex(i == g_sel_chn ? 0x8b5cf6 : 0x2a2a2a), 0);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_border_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_outline_opa(b, LV_OPA_TRANSP, 0);

        l = lv_label_create(b);
        lv_label_set_text(l, cam_names[i]);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
        lv_obj_center(l);

        lv_obj_add_event_cb(b, cam_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        g_cam_btns[i] = b;
    }
}

lv_obj_t *dashcam_playback_create(lv_obj_t *parent, struct dashcam_engine *engine)
{
    g_engine = engine;

    lv_obj_t *screen = lv_obj_create(parent);
    lv_obj_set_size(screen, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(screen, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(screen, LV_OPA_TRANSP, 0);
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

    lv_style_init(&g_style_list_item);
    lv_style_set_border_opa(&g_style_list_item, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_list_item, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_list_item, LV_OPA_TRANSP);
    lv_style_set_bg_opa(&g_style_list_item, LV_OPA_TRANSP);
    lv_style_set_radius(&g_style_list_item, 4);
    lv_style_set_pad_all(&g_style_list_item, 4);

    lv_style_init(&g_style_active);
    lv_style_set_border_opa(&g_style_active, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_active, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_active, LV_OPA_TRANSP);
    lv_style_set_border_color(&g_style_active, lv_color_hex(0x8b5cf6));
    lv_style_set_border_width(&g_style_active, 2);
    lv_style_set_border_opa(&g_style_active, LV_OPA_COVER);

    lv_style_init(&g_style_thumb);
    lv_style_set_border_opa(&g_style_thumb, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_thumb, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_thumb, LV_OPA_TRANSP);
    lv_style_set_bg_color(&g_style_thumb, lv_color_hex(0x2a2a3a));
    lv_style_set_bg_opa(&g_style_thumb, LV_OPA_COVER);
    lv_style_set_radius(&g_style_thumb, 4);
    lv_style_set_text_color(&g_style_thumb, lv_color_hex(0x666688));

    lv_style_init(&g_style_ts);
    lv_style_set_border_opa(&g_style_ts, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_ts, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_ts, LV_OPA_TRANSP);
    lv_style_set_text_color(&g_style_ts, lv_color_hex(0xDDDDDD));

    lv_style_init(&g_style_dur);
    lv_style_set_border_opa(&g_style_dur, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_dur, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_dur, LV_OPA_TRANSP);
    lv_style_set_text_color(&g_style_dur, lv_color_hex(0x888888));

    lv_style_init(&g_style_cam_toggle);
    lv_style_set_radius(&g_style_cam_toggle, 13);
    lv_style_set_bg_opa(&g_style_cam_toggle, LV_OPA_COVER);
    lv_style_set_border_opa(&g_style_cam_toggle, LV_OPA_TRANSP);
    lv_style_set_shadow_opa(&g_style_cam_toggle, LV_OPA_TRANSP);
    lv_style_set_outline_opa(&g_style_cam_toggle, LV_OPA_TRANSP);

    /* ---- top bar ---- */
    /* Date button (top left) */
    lv_obj_t *date_btn = lv_btn_create(screen);
    lv_obj_set_size(date_btn, 180, 30);
    lv_obj_align(date_btn, LV_ALIGN_TOP_LEFT, 10, 6);
    lv_obj_set_style_bg_color(date_btn, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_opa(date_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(date_btn, 6, 0);
    lv_obj_set_style_border_opa(date_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_opa(date_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_opa(date_btn, LV_OPA_TRANSP, 0);
    g_date_label = lv_label_create(date_btn);
    char ds[32];
    time_t tn = time(NULL);
    struct tm *lt = localtime(&tn);
    strftime(ds, sizeof(ds), "%Y-%m-%d", lt);
    lv_label_set_text(g_date_label, ds);
    lv_obj_set_style_text_color(g_date_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(g_date_label, &lv_font_montserrat_14, 0);
    lv_obj_align(g_date_label, LV_ALIGN_LEFT_MID, 26, 0);
    /* calendar icon */
    lv_obj_t *cal_icon = lv_label_create(date_btn);
    lv_label_set_text(cal_icon, LV_SYMBOL_LIST);
    lv_obj_set_style_text_color(cal_icon, lv_color_hex(0xaaaaaa), 0);
    lv_obj_set_style_text_font(cal_icon, &lv_font_montserrat_14, 0);
    lv_obj_align(cal_icon, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_add_event_cb(date_btn, date_btn_cb, LV_EVENT_CLICKED, NULL);
    /* dropdown arrow */
    g_arr_label = lv_label_create(date_btn);
    lv_label_set_text(g_arr_label, LV_SYMBOL_DOWN);
    lv_obj_set_style_text_color(g_arr_label, lv_color_hex(0xaaaaaa), 0);
    lv_obj_set_style_text_font(g_arr_label, &lv_font_montserrat_14, 0);
    lv_obj_align(g_arr_label, LV_ALIGN_RIGHT_MID, -6, 0);

    /* Calendar popup */
    g_calendar = lv_calendar_create(screen);
    lv_obj_set_style_text_color(g_calendar, lv_color_hex(0x333333), LV_PART_MAIN);
    lv_obj_set_size(g_calendar, 360, 360);
    lv_obj_align_to(g_calendar, date_btn, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    lv_obj_set_style_bg_color(g_calendar, lv_color_hex(0xe8f5e9), 0);
    lv_obj_set_style_bg_opa(g_calendar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_calendar, 6, 0);
    lv_obj_set_style_pad_all(g_calendar, 4, 0);
    lv_obj_add_flag(g_calendar, LV_OBJ_FLAG_HIDDEN);
    g_cal_hdr = lv_calendar_header_dropdown_create(g_calendar);
    lv_calendar_header_dropdown_set_year_list(g_calendar,
                                              "2035\n2034\n2033\n2032\n2031\n2030\n2029\n2028\n"
                                              "2027\n2026\n2025\n2024\n2023\n2022\n2021\n2020");
    time_t tn2 = time(NULL);
    struct tm *lt2 = localtime(&tn2);
    int this_year = lt2->tm_year + 1900;
    int this_mon = lt2->tm_mon + 1;
    int this_day = lt2->tm_mday;
    g_sel_year = this_year;
    g_sel_month = this_mon;
    g_sel_day = this_day;
    lv_calendar_set_today_date(g_calendar, this_year, this_mon, this_day);
    lv_calendar_set_showed_date(g_calendar, this_year, this_mon);
    /* sync dropdowns to current year/month */
    lv_obj_t *year_dd = lv_obj_get_child(g_cal_hdr, 0);
    lv_obj_t *mon_dd = lv_obj_get_child(g_cal_hdr, 1);
    if (year_dd)
        lv_dropdown_set_selected(year_dd, 2035 - this_year);
    if (mon_dd)
        lv_dropdown_set_selected(mon_dd, this_mon - 1);
    lv_obj_add_event_cb(g_calendar, calendar_event_cb, LV_EVENT_ALL, NULL);

    /* Video / Evt / Pic toggle */
    lv_obj_t *cam_toggle = lv_obj_create(screen);
    lv_obj_set_size(cam_toggle, 266, 32);
    lv_obj_align(cam_toggle, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_style_bg_color(cam_toggle, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_opa(cam_toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cam_toggle, 14, 0);
    lv_obj_set_style_border_opa(cam_toggle, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(cam_toggle, 0, 0);
    lv_obj_clear_flag(cam_toggle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(cam_toggle, LV_FLEX_FLOW_ROW);

    g_btn_video = lv_btn_create(cam_toggle);
    lv_obj_set_size(g_btn_video, 80, 28);
    lv_obj_add_style(g_btn_video, &g_style_cam_toggle, 0);
    lv_obj_set_style_bg_color(g_btn_video, lv_color_hex(0x8b5cf6), 0);
    lv_obj_add_event_cb(g_btn_video, btn_video_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *vl = lv_label_create(g_btn_video);
    lv_label_set_text(vl, LV_SYMBOL_VIDEO " Video");
    lv_obj_set_style_text_font(vl, &lv_font_montserrat_14, 0);
    lv_obj_center(vl);

    g_btn_evt = lv_btn_create(cam_toggle);
    lv_obj_set_size(g_btn_evt, 80, 28);
    lv_obj_add_style(g_btn_evt, &g_style_cam_toggle, 0);
    lv_obj_set_style_bg_color(g_btn_evt, lv_color_hex(0x2a2a2a), 0);
    lv_obj_add_event_cb(g_btn_evt, btn_evt_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(g_btn_evt);
    lv_label_set_text(cl, LV_SYMBOL_WARNING " Evt");
    lv_obj_set_style_text_font(cl, &lv_font_montserrat_14, 0);
    lv_obj_center(cl);

    g_btn_pic = lv_btn_create(cam_toggle);
    lv_obj_set_size(g_btn_pic, 80, 28);
    lv_obj_add_style(g_btn_pic, &g_style_cam_toggle, 0);
    lv_obj_set_style_bg_color(g_btn_pic, lv_color_hex(0x2a2a2a), 0);
    lv_obj_add_event_cb(g_btn_pic, btn_pic_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(g_btn_pic);
    lv_label_set_text(pl, LV_SYMBOL_IMAGE " Pic");
    lv_obj_set_style_text_font(pl, &lv_font_montserrat_14, 0);
    lv_obj_center(pl);

    /* Setting button (top right) */
    lv_obj_t *btn_settings = lv_btn_create(screen);
    lv_obj_set_size(btn_settings, 32, 32);
    lv_obj_align(btn_settings, LV_ALIGN_TOP_RIGHT, -10, 5);
    lv_obj_add_style(btn_settings, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(btn_settings, btn_settings_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *stl = lv_label_create(btn_settings);
    lv_label_set_text(stl, LV_SYMBOL_SETTINGS);
    lv_obj_center(stl);

    /* Delete button (top right) */
    lv_obj_t *btn_del = lv_btn_create(screen);
    lv_obj_set_size(btn_del, 70, 32);
    lv_obj_align(btn_del, LV_ALIGN_TOP_RIGHT, -50, 5);
    lv_obj_add_style(btn_del, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(btn_del, btn_delete_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *dl = lv_label_create(btn_del);
    lv_label_set_text(dl, LV_SYMBOL_TRASH);
    lv_obj_center(dl);

    /* Lock button, left of Delete */
    lv_obj_t *btn_lock = lv_btn_create(screen);
    lv_obj_set_size(btn_lock, 70, 32);
    lv_obj_align(btn_lock, LV_ALIGN_TOP_RIGHT, -130, 5);
    lv_obj_add_style(btn_lock, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(btn_lock, btn_lock_cb, LV_EVENT_CLICKED, NULL);
    /* No lock glyph in LVGL's built-in symbol set; SAVE ("keep") is the
     * closest metaphor for protecting a file from loop cleanup. */
    lv_obj_t *ll = lv_label_create(btn_lock);
    lv_label_set_text(ll, LV_SYMBOL_SAVE);
    lv_obj_center(ll);

    /* ---- left: camera buttons ---- */
    lv_obj_t *cam_panel = lv_obj_create(screen);
    lv_obj_set_size(cam_panel, 80, lv_pct(90));
    lv_obj_set_pos(cam_panel, 5, 42);
    lv_obj_set_style_bg_opa(cam_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(cam_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(cam_panel, 0, 0);
    lv_obj_set_flex_flow(cam_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cam_panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cam_panel, 12, 0);

    dashcam_create_cam_buttons(cam_panel);

    /* ---- center: file list (full area) ---- */
    lv_obj_t *list_panel = lv_obj_create(screen);
    lv_obj_set_size(list_panel, 924, 460);
    lv_obj_set_pos(list_panel, 95, 42);
    lv_obj_set_style_bg_color(list_panel, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_opa(list_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(list_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(list_panel, 6, 0);
    lv_obj_set_style_radius(list_panel, 8, 0);
    lv_obj_clear_flag(list_panel, LV_OBJ_FLAG_SCROLLABLE);

    g_file_list = lv_obj_create(list_panel);
    lv_obj_set_size(g_file_list, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(g_file_list, 0, 0);
    lv_obj_set_style_bg_opa(g_file_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(g_file_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_file_list, 4, 0);
    lv_obj_set_style_pad_row(g_file_list, 8, 0);
    lv_obj_set_style_pad_column(g_file_list, 8, 0);
    lv_obj_set_flex_flow(g_file_list, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_scrollbar_mode(g_file_list, LV_SCROLLBAR_MODE_OFF);
    /* Also catch swipes starting in the gaps between cards */
    lv_obj_add_event_cb(g_file_list, file_list_gesture_cb, LV_EVENT_ALL, NULL);

    /* ---- player (hidden until playing) ---- */
    g_player_obj = lv_aic_player_create(screen);
    /* lv_image (the player's base class) drops LV_OBJ_FLAG_CLICKABLE, so taps
     * on the video would reach the file-list cards underneath and restart
     * playback. Make the player consume them instead. */
    lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_player_obj, player_gesture_cb, LV_EVENT_ALL, NULL);
    lv_obj_set_pos(g_player_obj, 95, 42);
    lv_obj_set_size(g_player_obj, 924, 460);
    lv_aic_player_set_width(g_player_obj, 924);
    lv_aic_player_set_height(g_player_obj, 460);
    lv_aic_player_set_draw_layer(g_player_obj, LV_AIC_PLAYER_LAYER_VIDEO);
    lv_aic_player_set_auto_restart(g_player_obj, false);
    lv_obj_add_flag(g_player_obj, LV_OBJ_FLAG_HIDDEN);

    /* picture image view */
    g_pic_view = lv_image_create(screen);
    lv_obj_set_pos(g_pic_view, 95, 42);
    lv_obj_set_size(g_pic_view, 924, 460);
    lv_image_set_inner_align(g_pic_view, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_set_style_bg_color(g_pic_view, lv_color_hex(0x000000), 0);

    /* Progress bar */
    g_progress_bar = lv_bar_create(screen);
    lv_obj_set_size(g_progress_bar, 924, 5);
    lv_obj_set_pos(g_progress_bar, 95, 498);
    lv_obj_set_style_bg_color(g_progress_bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_progress_bar, LV_OPA_20, 0);
    lv_bar_set_range(g_progress_bar, 0, 100);
    lv_bar_set_value(g_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_progress_bar, lv_color_hex(0xef4444), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_progress_bar, LV_OPA_20, LV_PART_INDICATOR);
    lv_obj_add_event_cb(g_progress_bar, knob_seek_cb, LV_EVENT_ALL, NULL);

    g_progress_knob = lv_obj_create(screen);
    lv_obj_set_size(g_progress_knob, 10, 10);
    lv_obj_set_pos(g_progress_knob, 95 - 5, 498 - 2);
    lv_obj_set_style_bg_color(g_progress_knob, lv_color_hex(0xef4444), 0);
    lv_obj_set_style_bg_opa(g_progress_knob, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(g_progress_knob, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_progress_knob, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_flag(g_progress_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_progress_knob, knob_seek_cb, LV_EVENT_ALL, NULL);
    lv_obj_move_foreground(g_progress_knob);

    g_play_state = PS_STOPPED;

    /* ---- bottom control bar ---- */
    lv_obj_t *ctrl_bar = lv_obj_create(screen);
    lv_obj_set_size(ctrl_bar, lv_pct(100), 50);
    lv_obj_set_pos(ctrl_bar, 0, 510);
    lv_obj_set_style_bg_color(ctrl_bar, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_opa(ctrl_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(ctrl_bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(ctrl_bar, 0, 0);
    lv_obj_clear_flag(ctrl_bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ctrl_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ctrl_bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ctrl_bar, 20, 0);

    /* Return */
    lv_obj_t *br = lv_btn_create(ctrl_bar);
    lv_obj_set_size(br, 80, 34);
    lv_obj_add_style(br, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(br, btn_stop_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *brl = lv_label_create(br);
    lv_label_set_text(brl, LV_SYMBOL_LEFT " List");
    lv_obj_center(brl);

    /* Prev */
    lv_obj_t *bp = lv_btn_create(ctrl_bar);
    lv_obj_set_size(bp, 50, 34);
    lv_obj_add_style(bp, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(bp, btn_prev_cb, LV_EVENT_CLICKED, NULL);
    pl = lv_label_create(bp);
    lv_label_set_text(pl, LV_SYMBOL_PREV);
    lv_obj_center(pl);

    /* Play / Pause */
    lv_obj_t *bplay = lv_btn_create(ctrl_bar);
    lv_obj_set_size(bplay, 100, 36);
    lv_obj_add_style(bplay, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(bplay, btn_play_pause_cb, LV_EVENT_CLICKED, NULL);
    g_play_btn_label = lv_label_create(bplay);
    lv_label_set_text(g_play_btn_label, LV_SYMBOL_PLAY " Play");
    lv_obj_center(g_play_btn_label);

    /* Stop */
    lv_obj_t *bs = lv_btn_create(ctrl_bar);
    lv_obj_set_size(bs, 50, 34);
    lv_obj_add_style(bs, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(bs, btn_stop_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sl = lv_label_create(bs);
    lv_label_set_text(sl, LV_SYMBOL_STOP);
    lv_obj_center(sl);

    /* Next */
    lv_obj_t *bn = lv_btn_create(ctrl_bar);
    lv_obj_set_size(bn, 50, 34);
    lv_obj_add_style(bn, &g_style_ctrl_btn, 0);
    lv_obj_add_event_cb(bn, btn_next_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(bn);
    lv_label_set_text(nl, LV_SYMBOL_NEXT);
    lv_obj_center(nl);

    /* keep top bar + calendar on top */
    lv_obj_move_foreground(date_btn);
    lv_obj_move_foreground(cam_toggle);
    lv_obj_move_foreground(g_calendar);

    return screen;
}
