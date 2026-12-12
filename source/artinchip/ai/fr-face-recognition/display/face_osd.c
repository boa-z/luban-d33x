// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_osd.h"

#include <stdio.h>
#include <string.h>

static const char glyphs[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ#.-_";
static const uint8_t font[][7] = {
 {0,0,0,0,0,0,0},{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14},
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{1,1,1,1,17,17,14},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},{10,31,10,31,10,0,0},{0,0,0,0,0,12,12},{0,0,0,31,0,0,0},{0,0,0,0,0,0,31}
};

struct osd_color {
    uint8_t y;
    uint8_t u;
    uint8_t v;
};

static const struct osd_color track_palette[] = {
    {210, 170, 16},  /* cyan */
    {220, 16, 146},  /* yellow */
    {180, 200, 200}, /* magenta */
    {200, 60, 210},  /* orange */
    {190, 200, 70},  /* blue */
    {210, 70, 70},   /* green */
};

static int glyph_index(char c)
{
    const char *position = strchr(glyphs, c);

    return position ? (int)(position - glyphs) : 0;
}

static struct osd_color track_color(uint32_t track_id)
{
    size_t count = sizeof(track_palette) / sizeof(track_palette[0]);

    return track_palette[(track_id ? track_id - 1U : 0U) % count];
}

static void put_pixel(uint8_t *y_plane, uint8_t *uv_plane, int width,
                      int height, int x, int y, struct osd_color color)
{
    int pair;

    if (x < 0 || y < 0 || x >= width || y >= height)
        return;
    y_plane[y * width + x] = color.y;
    pair = x & ~1;
    uv_plane[y * width + pair] = color.u;
    uv_plane[y * width + pair + 1] = color.v;
}

static void fill_rect(uint8_t *y_plane, uint8_t *uv_plane, int width,
                      int height, int x, int y, int rect_width,
                      int rect_height, struct osd_color color)
{
    int row;
    int column;

    for (row = 0; row < rect_height; ++row)
        for (column = 0; column < rect_width; ++column)
            put_pixel(y_plane, uv_plane, width, height, x + column,
                      y + row, color);
}

static void draw_box(uint8_t *y_plane, uint8_t *uv_plane, int width,
                     int height, const struct fr_face *face,
                     struct osd_color color)
{
    int x0 = (int)face->x;
    int y0 = (int)face->y;
    int x1 = (int)(face->x + face->w);
    int y1 = (int)(face->y + face->h);
    int thickness;
    int position;

    for (thickness = 0; thickness < 3; ++thickness) {
        for (position = x0; position <= x1; ++position) {
            put_pixel(y_plane, uv_plane, width, height, position,
                      y0 + thickness, color);
            put_pixel(y_plane, uv_plane, width, height, position,
                      y1 - thickness, color);
        }
        for (position = y0; position <= y1; ++position) {
            put_pixel(y_plane, uv_plane, width, height, x0 + thickness,
                      position, color);
            put_pixel(y_plane, uv_plane, width, height, x1 - thickness,
                      position, color);
        }
    }
}

static void draw_text(uint8_t *y_plane, uint8_t *uv_plane, int width,
                      int height, int x, int y, const char *text,
                      int scale, struct osd_color color)
{
    int advance = 6 * scale;

    for (; *text; ++text, x += advance) {
        int glyph = glyph_index(*text);
        int row;
        int column;

        for (row = 0; row < 7; ++row) {
            for (column = 0; column < 5; ++column) {
                int dy;
                int dx;

                if (!(font[glyph][row] & (1 << (4 - column))))
                    continue;
                for (dy = 0; dy < scale; ++dy)
                    for (dx = 0; dx < scale; ++dx)
                        put_pixel(y_plane, uv_plane, width, height,
                                  x + column * scale + dx,
                                  y + row * scale + dy, color);
            }
        }
    }
}

void fr_draw_nv16_face_osd(uint8_t *y_plane, uint8_t *uv_plane, int width,
                           int height, const struct fr_track *track)
{
    const struct osd_color background = {32, 128, 128};
    const struct osd_color secondary = {220, 128, 128};
    struct osd_color primary;
    char label[48];
    char detail[32];
    int label_width;
    int detail_width;
    int panel_width;
    int panel_height = 27;
    int x;
    int y;

    if (!track || !track->face.valid || !y_plane || !uv_plane)
        return;

    primary = track_color(track->track_id);
    draw_box(y_plane, uv_plane, width, height, &track->face, primary);

    if (track->decision.stable && track->decision.person_id) {
        snprintf(label, sizeof(label), "T%02u P%02u %s", track->track_id,
                 track->decision.person_id, track->decision.alias);
    } else {
        snprintf(label, sizeof(label), "T%02u UNKNOWN", track->track_id);
    }
    snprintf(detail, sizeof(detail), "D%.2f I%.2f", track->face.score,
             track->decision.best_cosine);

    label_width = (int)strlen(label) * 12;
    detail_width = (int)strlen(detail) * 6;
    panel_width = (label_width > detail_width ? label_width : detail_width) + 8;
    if (panel_width > width)
        panel_width = width;

    x = (int)track->face.x;
    if (x + panel_width > width)
        x = width - panel_width;
    if (x < 0)
        x = 0;
    y = (int)track->face.y - panel_height - 2;
    if (y < 0)
        y = (int)(track->face.y + track->face.h + 2.0f);
    if (y + panel_height > height)
        y = height - panel_height;
    if (y < 0)
        y = 0;

    fill_rect(y_plane, uv_plane, width, height, x, y, panel_width,
              panel_height, background);
    fill_rect(y_plane, uv_plane, width, height, x, y, 4, panel_height,
              primary);
    draw_text(y_plane, uv_plane, width, height, x + 6, y + 2, label, 2,
              primary);
    draw_text(y_plane, uv_plane, width, height, x + 6, y + 18, detail, 1,
              secondary);
}

void fr_draw_nv16_fps_osd(uint8_t *y_plane, uint8_t *uv_plane, int width,
                          int height, float fps)
{
    const struct osd_color background = {32, 128, 128};
    const struct osd_color foreground = {220, 128, 128};
    char label[24];
    int panel_width;

    if (!y_plane || !uv_plane || width <= 0 || height <= 0)
        return;
    snprintf(label, sizeof(label), "FPS %.1f", fps);
    panel_width = (int)strlen(label) * 12 + 8;
    if (panel_width > width)
        panel_width = width;
    fill_rect(y_plane, uv_plane, width, height, 0, 0, panel_width, 19,
              background);
    draw_text(y_plane, uv_plane, width, height, 4, 2, label, 2, foreground);
}
