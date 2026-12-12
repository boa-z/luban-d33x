/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lvgl.h"
#include "aic_ui.h"
#include "ui_main.h"

static lv_obj_t *status_label;
static lv_obj_t *touch_label;
static lv_obj_t *link_label;
static lv_obj_t *mode_value;
static lv_obj_t *layers_value;
static lv_obj_t *speed_value;
static lv_obj_t *radar_img;
static lv_obj_t *scanbar_img;
static lv_obj_t *logo_img;
static lv_obj_t *link_img;

static unsigned int touch_count;
static unsigned int color_index;
static unsigned int mode_index;
static unsigned int speed_index;
static unsigned int layers_index;

static const uint32_t scene_colors[] = {
    0x00e5ff,
    0xff2fd0,
    0xffb300,
    0x7cff6b,
};

static const uint32_t speed_values[] = {20, 40, 60};

static const uint32_t layer_masks[] = {0xff, 0x3b, 0x10, 0x7f};

static const char *layer_names[] = {"ALL", "FX", "CORE", "NO HUD"};

enum {
    BTN_SHOW = 0,
    BTN_HIDE,
    BTN_START,
    BTN_STOP,
    BTN_SPEED,
    BTN_COLOR,
    BTN_MODE,
    BTN_LAYERS,
};

typedef struct {
    lv_obj_t *normal;
    lv_obj_t *pressed;
    int kind;
} ui_btn_t;

static void set_pressed(ui_btn_t *b, bool pressed)
{
    if (b == NULL)
        return;

    if (pressed) {
        lv_obj_add_flag(b->normal, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(b->pressed, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(b->normal, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(b->pressed, LV_OBJ_FLAG_HIDDEN);
    }
}

static void btn_pressed(lv_event_t *e)
{
    set_pressed(lv_event_get_user_data(e), true);
}

static void btn_released(lv_event_t *e)
{
    set_pressed(lv_event_get_user_data(e), false);
}

static void btn_clicked(lv_event_t *e)
{
    ui_btn_t *b = lv_event_get_user_data(e);

    if (b == NULL)
        return;

    switch (b->kind) {
    case BTN_SHOW:
        ui_bg_set_visible(true);
        lv_label_set_text(status_label, "SHOW");
        break;
    case BTN_HIDE:
        ui_bg_set_visible(false);
        lv_label_set_text(status_label, "HIDE");
        break;
    case BTN_START:
        ui_bg_set_running(true);
        lv_label_set_text(status_label, "START");
        break;
    case BTN_STOP:
        ui_bg_set_running(false);
        lv_label_set_text(status_label, "STOP");
        break;
    case BTN_SPEED:
        speed_index = (speed_index + 1) % (sizeof(speed_values) / sizeof(speed_values[0]));
        lv_label_set_text_fmt(speed_value, "%u ms", (unsigned)speed_values[speed_index]);
        ui_bg_set_period(speed_values[speed_index]);
        lv_label_set_text_fmt(status_label, "SPEED: %u ms",
                              (unsigned)speed_values[speed_index]);
        break;
    case BTN_COLOR:
        color_index = (color_index + 1) % (sizeof(scene_colors) / sizeof(scene_colors[0]));
        ui_bg_set_color(scene_colors[color_index]);
        lv_label_set_text_fmt(status_label, "COLOR: %06x",
                              (unsigned)scene_colors[color_index]);
        break;
    case BTN_MODE:
        mode_index ^= 1;
        lv_label_set_text(mode_value, mode_index ? "CUBE" : "ICO");
        ui_bg_set_mode(mode_index);
        lv_label_set_text_fmt(status_label, "MODE: %s",
                              mode_index ? "CUBE" : "ICO");
        break;
    case BTN_LAYERS:
        layers_index = (layers_index + 1) % (sizeof(layer_masks) / sizeof(layer_masks[0]));
        lv_label_set_text(layers_value, layer_names[layers_index]);
        ui_bg_set_layers(layer_masks[layers_index]);
        lv_label_set_text_fmt(status_label, "LAYERS: %s",
                              layer_names[layers_index]);
        break;
    }
}

static void swatch_clicked(lv_event_t *e)
{
    unsigned int idx = (unsigned int)(uintptr_t)lv_event_get_user_data(e);

    color_index = idx;
    ui_bg_set_color(scene_colors[idx]);
    lv_label_set_text_fmt(status_label, "COLOR: %06x",
                          (unsigned)scene_colors[idx]);
}

static void screen_pressed(lv_event_t *e)
{
    LV_UNUSED(e);

    touch_count++;
    lv_label_set_text_fmt(touch_label, "TOUCH: %u", touch_count);
}

static lv_obj_t *add_image(lv_obj_t *parent, const char *src, int x, int y)
{
    lv_obj_t *img = lv_image_create(parent);

    lv_image_set_src(img, src);
    lv_obj_set_pos(img, x, y);
    return img;
}

static lv_obj_t *add_label(lv_obj_t *parent, const char *text, int x, int y,
                           uint32_t color, lv_opa_t opa)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(label, opa, 0);
    return label;
}

static void anim_rotate_cb(void *var, int32_t v)
{
    lv_image_set_rotation((lv_obj_t *)var, v);
}

static void anim_opa_cb(void *var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void anim_y_cb(void *var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)var, v);
}

static void anim_rotate(lv_obj_t *obj, uint32_t duration)
{
    lv_anim_t a;

    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_rotate_cb);
    lv_anim_set_values(&a, 0, 3600);
    lv_anim_set_duration(&a, duration);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void anim_pulse(lv_obj_t *obj, int32_t lo, int32_t hi,
                       uint32_t duration)
{
    lv_anim_t a;

    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_set_values(&a, lo, hi);
    lv_anim_set_duration(&a, duration);
    lv_anim_set_playback_duration(&a, duration);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void anim_sweep(lv_obj_t *obj, int32_t from, int32_t to,
                       uint32_t duration)
{
    lv_anim_t a;

    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, duration);
    lv_anim_set_playback_duration(&a, duration);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void start_ui_anims(void)
{
    if (radar_img != NULL)
        anim_rotate(radar_img, 7000);
    if (logo_img != NULL) {
        lv_image_set_pivot(logo_img, 32, 32);
        anim_rotate(logo_img, 16000);
    }
    if (link_img != NULL)
        anim_pulse(link_img, 90, 255, 900);
    if (scanbar_img != NULL)
        anim_sweep(scanbar_img, 86, 450, 4200);
}

static void make_button(lv_obj_t *parent, const char *text, const char *icon,
                        int x, int y, int kind)
{
    ui_btn_t *b = lv_malloc_zeroed(sizeof(*b));
    lv_obj_t *btn;

    if (b == NULL)
        return;

    btn = lv_obj_create(parent);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, 140, 44);
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);

    b->kind = kind;
    b->normal = add_image(btn, LVGL_PATH(ui_btn.png), 0, 0);
    b->pressed = add_image(btn, LVGL_PATH(ui_btn_press.png), 0, 0);
    lv_obj_add_flag(b->pressed, LV_OBJ_FLAG_HIDDEN);

    add_image(btn, icon, 9, 9);
    add_label(btn, text, 42, 13, 0xffffff, 230);

    lv_obj_add_event_cb(btn, btn_pressed, LV_EVENT_PRESSED, b);
    lv_obj_add_event_cb(btn, btn_released, LV_EVENT_RELEASED, b);
    lv_obj_add_event_cb(btn, btn_released, LV_EVENT_PRESS_LOST, b);
    lv_obj_add_event_cb(btn, btn_clicked, LV_EVENT_CLICKED, b);
}

void ui_init_hw0(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_t *panel;
    lv_obj_t *label;

    if (scr == NULL)
        return;

    lv_obj_set_style_bg_opa(scr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, screen_pressed, LV_EVENT_PRESSED, NULL);

    panel = lv_obj_create(scr);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(panel, 12, 12);
    lv_obj_set_size(panel, 600, 540);
    lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, 0, 0);
    lv_obj_add_event_cb(panel, screen_pressed, LV_EVENT_PRESSED, NULL);

    add_image(panel, LVGL_PATH(ui_panel.png), 0, 0);
    logo_img = add_image(panel, LVGL_PATH(ui_logo.png), 18, 12);

    add_label(panel, "HOLOCORE", 92, 14, 0xffffff, 235);
    add_label(panel, "2.5D CONTROL MATRIX", 92, 38, 0x67e8f9, 190);

    link_img = add_image(panel, LVGL_PATH(ic_link.png), 548, 14);
    link_label = add_label(panel, "LINK", 500, 42, 0x7df9ff, 200);
    lv_obj_set_style_text_align(link_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(link_label, 76);

    add_image(panel, LVGL_PATH(ui_hero.png), 18, 86);
    add_label(panel, "CORE TELEMETRY", 28, 90, 0xbff6ff, 190);
    radar_img = add_image(panel, LVGL_PATH(ui_ring.png), 310, 86);
    lv_image_set_pivot(radar_img, 55, 55);

    add_image(panel, LVGL_PATH(ic_mode.png), 430, 88);
    add_label(panel, "MODE", 456, 88, 0x9fb3c8, 190);
    mode_value = add_label(panel, "ICO", 430, 106, 0xffffff, 230);

    add_image(panel, LVGL_PATH(ic_layers.png), 430, 124);
    add_label(panel, "LAYERS", 456, 124, 0x9fb3c8, 190);
    layers_value = add_label(panel, "ALL", 430, 142, 0xffffff, 230);

    add_image(panel, LVGL_PATH(ic_speed.png), 430, 160);
    add_label(panel, "SPEED", 456, 160, 0x9fb3c8, 190);
    speed_value = add_label(panel, "20 ms", 430, 178, 0xffffff, 230);

    make_button(panel, "SHOW", LVGL_PATH(ic_show.png), 12, 198,
                BTN_SHOW);
    make_button(panel, "HIDE", LVGL_PATH(ic_hide.png), 158, 198,
                BTN_HIDE);
    make_button(panel, "START", LVGL_PATH(ic_play.png), 304, 198,
                BTN_START);
    make_button(panel, "STOP", LVGL_PATH(ic_stop.png), 450, 198,
                BTN_STOP);

    make_button(panel, "SPEED", LVGL_PATH(ic_speed.png), 12, 244,
                BTN_SPEED);
    make_button(panel, "COLOR", LVGL_PATH(ic_color.png), 158, 244,
                BTN_COLOR);
    make_button(panel, "MODE", LVGL_PATH(ic_mode.png), 304, 244,
                BTN_MODE);
    make_button(panel, "LAYERS", LVGL_PATH(ic_layers.png), 450, 244,
                BTN_LAYERS);

    add_label(panel, "PALETTE", 162, 304, 0x9fb3c8, 190);
    for (int i = 0; i < 4; i++) {
        static const char *const sw_src[4] = {
            LVGL_PATH(sw_cyan.svg), LVGL_PATH(sw_magenta.svg),
            LVGL_PATH(sw_amber.svg), LVGL_PATH(sw_lime.svg),
        };
        lv_obj_t *sw = add_image(panel, sw_src[i], 18 + i * 34, 300);

        lv_obj_add_flag(sw, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(sw, swatch_clicked, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)i);
    }

    add_image(panel, LVGL_PATH(ui_hex.png), 18, 332);
    add_image(panel, LVGL_PATH(ui_status.png), 18, 384);

    status_label = add_label(panel, "LOCAL: init", 32, 394, 0xb8e986, 220);
    lv_obj_set_width(status_label, 528);
    lv_label_set_long_mode(status_label, LV_LABEL_LONG_MODE_WRAP);

    add_label(panel, "HW0 // CONTROL NODE", 18, 460, 0x67e8f9, 160);
    add_image(panel, LVGL_PATH(ic_touch.png), 400, 456);
    label = add_label(panel, "TOUCH: 0", 430, 460, 0x9fb3c8, 180);
    touch_label = label;

    scanbar_img = add_image(panel, LVGL_PATH(ui_scanbar.png), 18, 86);
    lv_obj_set_style_opa(scanbar_img, 160, 0);

    lv_label_set_text(status_label, "LOCAL: holo background");
    lv_label_set_text(link_label, "LINKED");

    start_ui_anims();
    lv_obj_invalidate(scr);
}
