/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lvgl.h"
#include "holo_scene.h"
#include "ui_main.h"

static lv_obj_t *bg_scene;

static lv_display_t *display_get_background(void)
{
    lv_display_t *def = lv_display_get_default();
    lv_display_t *disp = lv_display_get_next(NULL);

    if (disp == NULL || lv_display_get_next(disp) == NULL)
        return NULL;

    return (disp == def) ? lv_display_get_next(disp) : disp;
}

static void bg_create(lv_display_t *disp)
{
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_t *content;

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x03050a), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);

    content = lv_obj_create(scr);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(content, 0, 0);
    lv_obj_set_size(content, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_pad_all(content, 0, 0);

    bg_scene = holo_scene_create(content);
    lv_obj_invalidate(scr);
}

void ui_bg_set_running(bool running)
{
    if (bg_scene)
        holo_scene_set_running(bg_scene, running);
}

void ui_bg_set_visible(bool visible)
{
    if (bg_scene == NULL)
        return;

    if (visible)
        lv_obj_remove_flag(bg_scene, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(bg_scene, LV_OBJ_FLAG_HIDDEN);
}

void ui_bg_set_period(uint32_t period_ms)
{
    if (bg_scene)
        holo_scene_set_period(bg_scene, period_ms);
}

void ui_bg_set_color(uint32_t rgb)
{
    if (bg_scene)
        holo_scene_set_color(bg_scene, rgb);
}

void ui_bg_set_mode(uint32_t mode)
{
    if (bg_scene)
        holo_scene_set_mode(bg_scene, mode);
}

void ui_bg_set_layers(uint32_t layers)
{
    if (bg_scene)
        holo_scene_set_layers(bg_scene, layers);
}

void ui_init(void)
{
    lv_display_t *bg_disp = display_get_background();

    if (bg_disp)
        bg_create(bg_disp);

    ui_init_hw0();
}
