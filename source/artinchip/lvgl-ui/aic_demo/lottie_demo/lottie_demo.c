/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if LV_USE_LOTTIE

#define ASSET_DIR   "/usr/local/share/lvgl_data/lottie/"
#define ASSET_LIST  ASSET_DIR "assets.txt"
#define STRESS_LIST ASSET_DIR "assets_stress.txt"
#define MAX_ASSETS  320
#define MAX_NAME    128
#define DEMO_W      1024
#define DEMO_H      600
#define SWITCH_MS   10000

static char s_names[MAX_ASSETS][MAX_NAME];
static int s_count;
static int s_index;
static bool s_budget_default;
static lv_obj_t *s_scr;
static lv_obj_t *s_lottie;
static lv_obj_t *s_label;
static lv_draw_buf_t *s_draw_buf;
static lv_timer_t *s_timer;

static void next_cb(lv_event_t *event);

static void asset_size(const char *path, int *w, int *h)
{
    FILE *f = fopen(path, "rb");
    long size;
    int depth = 0;

    *w = DEMO_W;
    *h = DEMO_H;
    if(!f) return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(size <= 0 || size > (4 << 20)) {
        fclose(f);
        return;
    }
    char *buf = malloc((size_t)size + 1);
    if(!buf) {
        fclose(f);
        return;
    }
    size_t n = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[n] = '\0';

    for(size_t i = 0; i < n; i++) {
        char c = buf[i];
        if(c == '"') {
            size_t j = i + 1;
            while(j < n && buf[j] != '"') j += (buf[j] == '\\') ? 2 : 1;
            if(depth == 1 && j == i + 2 && (buf[i + 1] == 'w' || buf[i + 1] == 'h')) {
                size_t k = j + 1;
                while(k < n && buf[k] != ':') k++;
                if(k < n) {
                    int v = atoi(buf + k + 1);
                    if(v > 0) {
                        if(buf[i + 1] == 'w') *w = v;
                        else *h = v;
                    }
                }
            }
            i = j;
        }
        else if(c == '{' || c == '[') depth++;
        else if(c == '}' || c == ']') depth--;
    }
    free(buf);
}

static void load_list(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[MAX_NAME * 2];

    if(!f) return;

    while(fgets(line, sizeof(line), f) && s_count < MAX_ASSETS) {
        char *p = line;
        char *end;

        while(*p == ' ' || *p == '\t') p++;
        end = p + strlen(p);
        while(end > p && (end[-1] == '\n' || end[-1] == '\r' ||
                          end[-1] == ' ' || end[-1] == '\t'))
            *--end = '\0';
        if(*p == '\0' || *p == '#') continue;

        strncpy(s_names[s_count], p, MAX_NAME - 1);
        s_names[s_count][MAX_NAME - 1] = '\0';
        s_count++;
    }

    fclose(f);
}

static void show_asset(int index)
{
    char path[512];
    char label[MAX_NAME + 32];
    int aw, ah, dw, dh;
    float fit;

    if(s_count == 0) return;
    s_index = (index % s_count + s_count) % s_count;

    snprintf(path, sizeof(path), "%s%s", ASSET_DIR, s_names[s_index]);
    if(access(path, R_OK) != 0) {
        snprintf(label, sizeof(label), "%d/%d  %s (missing)",
                 s_index + 1, s_count, s_names[s_index]);
        lv_label_set_text(s_label, label);
        printf("[LOTTIE_DEMO] missing %s\n", path);
        fflush(stdout);
        return;
    }

    asset_size(path, &aw, &ah);
    fit = (float)DEMO_W / aw;
    if((float)DEMO_H / ah < fit) fit = (float)DEMO_H / ah;
    dw = (int)(aw * fit + 0.5f);
    dh = (int)(ah * fit + 0.5f);
    if(dw < 1) dw = 1;
    if(dh < 1) dh = 1;

    if(s_lottie) {
        lv_obj_delete(s_lottie);
        s_lottie = NULL;
    }
    if(s_draw_buf) {
        lv_draw_buf_destroy(s_draw_buf);
        s_draw_buf = NULL;
    }
    s_draw_buf = lv_draw_buf_create(dw, dh, LV_COLOR_FORMAT_ARGB8888, 0);
    if(!s_draw_buf) {
        lv_label_set_text(s_label, "Lottie demo: draw_buf alloc failed");
        return;
    }

    if(s_budget_default) {
        setenv("LV_ARTVG_LOTTIE_MAX_FRAME_MS",
               strcmp(s_names[s_index], "lottiefiles-red_pocket_pop_up.json") == 0 ?
               "80" : "30", 1);
    }

    s_lottie = lv_lottie_create(s_scr);
    lv_lottie_set_draw_buf(s_lottie, s_draw_buf);
    lv_obj_set_size(s_lottie, dw, dh);
    lv_obj_center(s_lottie);
    lv_obj_set_style_border_width(s_lottie, 0, 0);
    lv_obj_add_flag(s_lottie, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_lottie, next_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_move_to_index(s_lottie, 0);
    lv_lottie_set_src_file(s_lottie, path);
    snprintf(label, sizeof(label), "%d/%d  %s", s_index + 1, s_count, s_names[s_index]);
    lv_label_set_text(s_label, label);
    printf("[LOTTIE_DEMO] index=%d/%d asset=%s\n", s_index + 1, s_count, s_names[s_index]);
    fflush(stdout);
}

static void next_cb(lv_event_t *event)
{
    LV_UNUSED(event);
    show_asset(s_index + 1);
    if(s_timer) lv_timer_reset(s_timer);
}

static void auto_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    show_asset(s_index + 1);
}

void ui_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_t *title;
    const char *only;
    const char *stress;
    const char *list;

    s_budget_default = getenv("LV_ARTVG_LOTTIE_MAX_FRAME_MS") == NULL;
    setenv("LV_ARTVG_LOTTIE_MAX_FRAME_MS", "30", 0);
    setenv("LV_ARTVG_LOTTIE_CPU_ASSETS", "lottiefiles-streetby_test_loading.json", 0);

    stress = getenv("LOTTIE_DEMO_STRESS");
    list = (stress && *stress) ? STRESS_LIST : ASSET_LIST;
    load_list(list);

    only = getenv("LOTTIE_DEMO_ONLY");
    if(only && *only) {
        strncpy(s_names[0], only, MAX_NAME - 1);
        s_names[0][MAX_NAME - 1] = '\0';
        s_count = 1;
    }

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b0c10), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    title = lv_label_create(scr);
    lv_label_set_text(title, "Lottie / ArtVG acceptance");
    lv_obj_set_style_text_color(title, lv_color_hex(0x9fd8d2), 0);
    lv_obj_set_style_bg_color(title, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(title, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(title, 4, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 8, 6);

    s_scr = scr;
    s_label = lv_label_create(scr);
    lv_label_set_text(s_label, "Lottie demo: no assets");
    lv_obj_set_style_text_color(s_label, lv_color_hex(0xc8d0d4), 0);
    lv_obj_set_style_bg_color(s_label, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_label, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(s_label, 4, 0);
    lv_obj_align(s_label, LV_ALIGN_BOTTOM_LEFT, 8, -6);

    if(s_count == 0) {
        printf("[LOTTIE_DEMO] asset list empty: %s\n", list);
        fflush(stdout);
        return;
    }

    printf("[LOTTIE_DEMO] list=%s count=%d\n", list, s_count);
    fflush(stdout);
    show_asset(0);
    s_timer = lv_timer_create(auto_cb, SWITCH_MS, NULL);
}

#else

void ui_init(void)
{
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_label_set_text(label, "lottie_demo: LV_USE_LOTTIE disabled");
    lv_obj_center(label);
}

#endif
