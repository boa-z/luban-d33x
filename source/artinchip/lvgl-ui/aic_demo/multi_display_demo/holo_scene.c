/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * HoloCore - a 2.5D vector scene rendered by the ArtVG engine.
 *
 * The scene is pure 2D vector output: 3D points are projected on the CPU,
 * depth sorted, then handed to LVGL's vector draw API which rasterizes every
 * path with ArtVG (gradients, strokes, additive blending).
 */

#include "holo_scene.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define HOLO_PI        3.14159265358979323846f
#define HOLO_W         1024.0f
#define HOLO_H         600.0f
#define HOLO_CX        512.0f
#define HOLO_CY        300.0f
#define HOLO_FOCAL     820.0f
#define HOLO_CAM_Z     950.0f
#define HOLO_CORE_X    200.0f
#define HOLO_CORE_Y    80.0f
#define HOLO_CORE_R    128.0f
#define HOLO_FLOOR_Y   (-210.0f)
#define HOLO_STARS     64
#define HOLO_RING_SEG  32

#define COL_SECOND     0xff2fd0u
#define COL_ACCENT     0x7c4dffu
#define COL_WHITE      0xffffffu

#define HOLO_L_STARS   0x01u
#define HOLO_L_FLOOR   0x02u
#define HOLO_L_BEAM    0x04u
#define HOLO_L_GLOW    0x08u
#define HOLO_L_CORE    0x10u
#define HOLO_L_RINGS   0x20u
#define HOLO_L_SCAN    0x40u
#define HOLO_L_HUD     0x80u
#define HOLO_L_ALL     0xffu

typedef struct {
    float x;
    float y;
    float z;
} vec3_t;

typedef struct {
    lv_fpoint_t s;
    float z;
    float k;
} proj_t;

typedef struct {
    lv_fpoint_t p[4];
    int n;
    float z;
    float light;
} face_t;

typedef struct {
    lv_obj_t *obj;
    lv_timer_t *timer;
    lv_vector_path_t *path;
    uint32_t last_tick;
    uint32_t color;
    uint32_t mode;
    uint32_t period;
    uint32_t seed;
    uint32_t layers;
    uint32_t frames;
    uint32_t draw_ms;
    uint32_t report_tick;
    float t;
    float yaw;
    float pitch;
    float roll;
    bool running;
    vec3_t star[HOLO_STARS];
    float star_speed[HOLO_STARS];
} holo_scene_t;

static const vec3_t ico_vertices[12] = {
    {0.0f, 1.0f, 1.61803398875f}, {0.0f, -1.0f, 1.61803398875f},
    {0.0f, 1.0f, -1.61803398875f}, {0.0f, -1.0f, -1.61803398875f},
    {1.0f, 1.61803398875f, 0.0f}, {-1.0f, 1.61803398875f, 0.0f},
    {1.0f, -1.61803398875f, 0.0f}, {-1.0f, -1.61803398875f, 0.0f},
    {1.61803398875f, 0.0f, 1.0f}, {1.61803398875f, 0.0f, -1.0f},
    {-1.61803398875f, 0.0f, 1.0f}, {-1.61803398875f, 0.0f, -1.0f},
};

static const uint8_t ico_faces[20][3] = {
    {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
    {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
    {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
    {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1},
};

static const vec3_t cube_vertices[8] = {
    {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
    {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1},
};

static const uint8_t cube_faces[6][4] = {
    {0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
    {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0},
};

static const uint8_t cube_edges[12][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 0},
    {4, 5}, {5, 6}, {6, 7}, {7, 4},
    {0, 4}, {1, 5}, {2, 6}, {3, 7},
};

static float clampf(float v, float lo, float hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static float rnd(holo_scene_t *s)
{
    s->seed = s->seed * 1664525u + 1013904223u;
    return (float)((s->seed >> 8) & 0xffffu) / 65535.0f;
}

static vec3_t v3(float x, float y, float z)
{
    vec3_t v = {x, y, z};
    return v;
}

static vec3_t rot3(vec3_t v, float yaw, float pitch, float roll)
{
    float cy = cosf(yaw), sy = sinf(yaw);
    float cp = cosf(pitch), sp = sinf(pitch);
    float cr = cosf(roll), sr = sinf(roll);
    float x1 = v.x * cy + v.z * sy;
    float z1 = -v.x * sy + v.z * cy;
    float y2 = v.y * cp - z1 * sp;
    float z2 = v.y * sp + z1 * cp;

    return v3(x1 * cr - y2 * sr, x1 * sr + y2 * cr, z2);
}

static vec3_t core_space(const holo_scene_t *s, vec3_t v)
{
    v = rot3(v, s->yaw, s->pitch, s->roll);
    v.x += HOLO_CORE_X;
    v.y += HOLO_CORE_Y;
    return v;
}

static proj_t project(vec3_t v)
{
    proj_t r;
    float z = v.z + HOLO_CAM_Z;

    if (z < 40.0f)
        z = 40.0f;

    r.k = HOLO_FOCAL / z;
    r.z = v.z;
    r.s.x = HOLO_CX + v.x * r.k;
    r.s.y = HOLO_CY - v.y * r.k;
    return r;
}

static lv_color32_t rgba32(uint32_t rgb, uint8_t a)
{
    return lv_color32_make((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, a);
}

static void fill_solid(lv_draw_vector_dsc_t *d, uint32_t rgb, lv_opa_t opa)
{
    lv_draw_vector_dsc_set_fill_color32(d, rgba32(rgb, 255));
    lv_draw_vector_dsc_set_fill_opa(d, opa);
}

static void stroke_solid(lv_draw_vector_dsc_t *d, uint32_t rgb, lv_opa_t opa,
                         float width)
{
    lv_draw_vector_dsc_set_stroke_color32(d, rgba32(rgb, 255));
    lv_draw_vector_dsc_set_stroke_opa(d, opa);
    lv_draw_vector_dsc_set_stroke_width(d, width);
    lv_draw_vector_dsc_set_stroke_cap(d, LV_VECTOR_STROKE_CAP_ROUND);
    lv_draw_vector_dsc_set_stroke_join(d, LV_VECTOR_STROKE_JOIN_ROUND);
}

static void batch_begin(holo_scene_t *s)
{
    lv_vector_path_clear(s->path);
}

static void batch_circle(holo_scene_t *s, float x, float y, float r)
{
    lv_fpoint_t c = {x, y};

    lv_vector_path_append_circle(s->path, &c, r, r);
}

static void batch_line(holo_scene_t *s, lv_fpoint_t a, lv_fpoint_t b)
{
    lv_vector_path_move_to(s->path, &a);
    lv_vector_path_line_to(s->path, &b);
}

static void batch_poly(holo_scene_t *s, const lv_fpoint_t *p, int n)
{
    lv_vector_path_move_to(s->path, &p[0]);

    for (int i = 1; i < n; i++)
        lv_vector_path_line_to(s->path, &p[i]);

    lv_vector_path_close(s->path);
}

static void batch_submit(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    lv_draw_vector_dsc_add_path(d, s->path);
}

static void star_spawn(holo_scene_t *s, int i)
{
    s->star[i].x = (rnd(s) - 0.5f) * 1900.0f;
    s->star[i].y = (rnd(s) - 0.30f) * 980.0f;
    s->star[i].z = 250.0f + rnd(s) * 1650.0f;
    s->star_speed[i] = 220.0f + rnd(s) * 620.0f;
}

static void draw_stars(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);

    batch_begin(s);
    for (int i = 0; i < HOLO_STARS; i++) {
        proj_t p = project(s->star[i]);
        float r;

        if (p.s.x < -30 || p.s.x > HOLO_W + 30 ||
            p.s.y < -30 || p.s.y > HOLO_H + 30)
            continue;

        r = clampf(2.4f * p.k, 0.6f, 3.4f);
        batch_circle(s, p.s.x, p.s.y, r);
    }
    fill_solid(d, COL_WHITE, 150);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    batch_begin(s);
    for (int i = 0; i < HOLO_STARS; i += 2) {
        proj_t p = project(s->star[i]);
        proj_t q = project(v3(s->star[i].x, s->star[i].y,
                              s->star[i].z + 75.0f));

        if (p.s.x < -30 || p.s.x > HOLO_W + 30 ||
            p.s.y < -30 || p.s.y > HOLO_H + 30)
            continue;

        batch_line(s, q.s, p.s);
    }
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, COL_SECOND, 40, 0.8f);
    batch_submit(s, d);
}

static void draw_floor(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    float off = fmodf(s->t * 190.0f, 260.0f);

    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_SRC_OVER);

    for (int i = -3; i <= 3; i++) {
        float x = i * 170.0f;
        proj_t near_p = project(v3(x, HOLO_FLOOR_Y, -320.0f));
        proj_t far_p = project(v3(x, HOLO_FLOOR_Y, 1900.0f));

        batch_begin(s);
        batch_line(s, far_p.s, near_p.s);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, s->color, 70, 1.0f);
        batch_submit(s, d);
    }

    for (int k = 0; k < 6; k++) {
        float z = -320.0f + k * 260.0f + off;
        proj_t l;
        proj_t r;

        if (z > 1900.0f)
            continue;

        l = project(v3(-720.0f, HOLO_FLOOR_Y, z));
        r = project(v3(720.0f, HOLO_FLOOR_Y, z));

        batch_begin(s);
        batch_line(s, l.s, r.s);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, s->color, 40, 1.0f);
        batch_submit(s, d);
    }

    {
        lv_fpoint_t ring[33];

        for (int i = 0; i <= 32; i++) {
            float a = 2.0f * HOLO_PI * i / 32.0f;
            vec3_t p = v3(HOLO_CORE_X + cosf(a) * 190.0f, HOLO_FLOOR_Y,
                          sinf(a) * 190.0f);

            ring[i] = project(p).s;
        }

        batch_begin(s);
        batch_poly(s, ring, 33);
        lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, s->color, 32, 1.2f);
        batch_submit(s, d);
    }
}

static void draw_beam(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    lv_fpoint_t pts[4];

    pts[0] = project(v3(HOLO_CORE_X - 55.0f, HOLO_CORE_Y - 30.0f, 0.0f)).s;
    pts[1] = project(v3(HOLO_CORE_X + 55.0f, HOLO_CORE_Y - 30.0f, 0.0f)).s;
    pts[2] = project(v3(HOLO_CORE_X + 95.0f, HOLO_FLOOR_Y, 0.0f)).s;
    pts[3] = project(v3(HOLO_CORE_X - 95.0f, HOLO_FLOOR_Y, 0.0f)).s;

    batch_begin(s);
    batch_poly(s, pts, 4);
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    fill_solid(d, s->color, 26);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);
}

static void sort_faces(face_t *faces, int n)
{
    for (int i = 1; i < n; i++) {
        face_t key = faces[i];
        int j = i - 1;

        while (j >= 0 && faces[j].z < key.z) {
            faces[j + 1] = faces[j];
            j--;
        }
        faces[j + 1] = key;
    }
}

static void draw_ico(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    face_t faces[20];
    vec3_t verts[12];
    float norm = HOLO_CORE_R / 1.90211303259f;

    for (int i = 0; i < 12; i++) {
        verts[i] = core_space(s, v3(ico_vertices[i].x * norm,
                                    ico_vertices[i].y * norm,
                                    ico_vertices[i].z * norm));
    }

    for (int i = 0; i < 20; i++) {
        face_t *f = &faces[i];
        float zsum = 0;

        f->n = 3;
        for (int j = 0; j < 3; j++) {
            proj_t p = project(verts[ico_faces[i][j]]);
            f->p[j] = p.s;
            zsum += p.z;
        }
        f->z = zsum / 3.0f;
        f->light = clampf((HOLO_CORE_R - f->z) / (2.0f * HOLO_CORE_R),
                          0.0f, 1.0f);
    }

    sort_faces(faces, 20);

    for (int b = 0; b < 3; b++) {
        int start = b * 20 / 3;
        int end = (b + 1) * 20 / 3;

        batch_begin(s);
        for (int i = start; i < end; i++)
            batch_poly(s, faces[i].p, faces[i].n);

        lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_SRC_OVER);
        fill_solid(d, b == 0 ? COL_ACCENT : (b == 1 ? s->color : COL_SECOND),
                   (lv_opa_t)(45 + 32 * b));
        stroke_solid(d, b == 2 ? COL_WHITE : s->color,
                     (lv_opa_t)(80 + 40 * b), 1.2f);
        batch_submit(s, d);
    }

    batch_begin(s);
    for (int i = 0; i < 12; i++) {
        proj_t p = project(verts[i]);

        batch_circle(s, p.s.x, p.s.y, 2.2f);
    }
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    fill_solid(d, COL_WHITE, 160);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    batch_begin(s);
    for (int i = 0; i < 12; i++) {
        proj_t p = project(verts[i]);

        batch_circle(s, p.s.x, p.s.y, 9.0f);
    }
    fill_solid(d, s->color, 18);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);
}

static void draw_cube(holo_scene_t *s, lv_draw_vector_dsc_t *d, float scale,
                      float yaw, float pitch, float roll, bool wireframe)
{
    face_t faces[6];
    vec3_t verts[8];

    for (int i = 0; i < 8; i++) {
        vec3_t v = v3(cube_vertices[i].x * scale,
                      cube_vertices[i].y * scale,
                      cube_vertices[i].z * scale);
        v = rot3(v, yaw, pitch, roll);
        v.x += HOLO_CORE_X;
        v.y += HOLO_CORE_Y;
        verts[i] = v;
    }

    if (!wireframe) {
        for (int i = 0; i < 6; i++) {
            face_t *f = &faces[i];
            float zsum = 0;

            f->n = 4;
            for (int j = 0; j < 4; j++) {
                proj_t p = project(verts[cube_faces[i][j]]);
                f->p[j] = p.s;
                zsum += p.z;
            }
            f->z = zsum / 4.0f;
            f->light = clampf((scale - f->z) / (2.0f * scale), 0.0f, 1.0f);
        }

        sort_faces(faces, 6);

        for (int b = 0; b < 3; b++) {
            int start = b * 2;
            int end = start + 2;

            batch_begin(s);
            for (int i = start; i < end; i++)
                batch_poly(s, faces[i].p, faces[i].n);

            lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_SRC_OVER);
            fill_solid(d, b == 0 ? COL_ACCENT : (b == 1 ? s->color : COL_SECOND),
                       (lv_opa_t)(50 + 25 * b));
            stroke_solid(d, s->color, (lv_opa_t)(70 + 40 * b), 1.4f);
            batch_submit(s, d);
        }
    }

    batch_begin(s);
    for (int i = 0; i < 12; i++) {
        proj_t a = project(verts[cube_edges[i][0]]);
        proj_t b = project(verts[cube_edges[i][1]]);

        batch_line(s, a.s, b.s);
    }
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, wireframe ? COL_SECOND : s->color,
                 wireframe ? 120 : 150, wireframe ? 1.4f : 2.0f);
    batch_submit(s, d);
}

static void draw_octa(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    static const vec3_t verts[6] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
        {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
    };
    static const uint8_t edges[12][2] = {
        {0, 2}, {2, 1}, {1, 3}, {3, 0}, {0, 4}, {4, 2},
        {2, 5}, {5, 0}, {1, 4}, {4, 3}, {3, 5}, {5, 1},
    };
    vec3_t p[6];
    float scale = HOLO_CORE_R * 0.55f;

    for (int i = 0; i < 6; i++) {
        vec3_t v = v3(verts[i].x * scale, verts[i].y * scale,
                      verts[i].z * scale);

        v = rot3(v, -s->yaw * 1.6f, s->pitch * 1.3f + 0.6f,
                 -s->roll * 1.2f);
        v.x += HOLO_CORE_X;
        v.y += HOLO_CORE_Y;
        p[i] = v;
    }

    batch_begin(s);
    for (int i = 0; i < 12; i++) {
        proj_t a = project(p[edges[i][0]]);
        proj_t b = project(p[edges[i][1]]);

        batch_line(s, a.s, b.s);
    }
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, COL_WHITE, 55, 1.0f);
    batch_submit(s, d);
}

static void draw_hex_shards(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    lv_fpoint_t hex[8][6];

    for (int i = 0; i < 8; i++) {
        float a = i * 2.0f * HOLO_PI / 8.0f + s->t * 0.25f;
        float r = 210.0f + (i % 3) * 35.0f;
        vec3_t c = v3(cosf(a) * r, sinf(a * 1.7f) * 80.0f,
                      sinf(a) * r);
        proj_t p;
        float rad;
        float rot;

        c = rot3(c, s->yaw * 0.6f, s->pitch * 0.5f, s->roll * 0.4f);
        c.x += HOLO_CORE_X;
        c.y += HOLO_CORE_Y;
        p = project(c);
        rad = clampf(12.0f * p.k, 6.0f, 18.0f);
        rot = s->t * 0.8f + i;

        for (int j = 0; j < 6; j++) {
            float ang = rot + j * HOLO_PI / 3.0f;

            hex[i][j].x = p.s.x + cosf(ang) * rad;
            hex[i][j].y = p.s.y + sinf(ang) * rad;
        }
    }

    batch_begin(s);
    for (int i = 0; i < 8; i++)
        batch_poly(s, hex[i], 6);
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    fill_solid(d, s->color, 22);
    stroke_solid(d, s->color, 70, 1.0f);
    batch_submit(s, d);
}

static void draw_tick_ring(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    proj_t c = project(v3(HOLO_CORE_X, HOLO_CORE_Y, 0.0f));

    batch_begin(s);
    for (int i = 0; i < 36; i++) {
        float a = i * 2.0f * HOLO_PI / 36.0f + s->t * 0.15f;
        float r0 = 225.0f;
        float r1 = (i % 3 == 0) ? 240.0f : 232.0f;
        lv_fpoint_t p0 = {c.s.x + cosf(a) * r0, c.s.y + sinf(a) * r0};
        lv_fpoint_t p1 = {c.s.x + cosf(a) * r1, c.s.y + sinf(a) * r1};

        batch_line(s, p0, p1);
    }
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, s->color, 55, 1.0f);
    batch_submit(s, d);
}

static void draw_core(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    proj_t c = project(v3(HOLO_CORE_X, HOLO_CORE_Y, 0.0f));
    float pulse = 1.0f + 0.12f * sinf(s->t * 3.2f);

    if (s->layers & HOLO_L_GLOW) {
        batch_begin(s);
        batch_circle(s, c.s.x, c.s.y, 70.0f * pulse);
        batch_circle(s, c.s.x, c.s.y, 110.0f * pulse);
        lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
        fill_solid(d, s->color, 12);
        lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
        batch_submit(s, d);
    }

    if (!(s->layers & HOLO_L_CORE))
        return;

    if (s->mode == 0) {
        draw_ico(s, d);
        draw_octa(s, d);
    } else {
        draw_cube(s, d, HOLO_CORE_R * 0.92f, s->yaw, s->pitch, s->roll,
                  false);
        draw_cube(s, d, HOLO_CORE_R * 0.52f, -s->yaw * 1.5f,
                  s->pitch * 0.8f + 0.7f, -s->roll * 1.4f, true);
    }

    draw_hex_shards(s, d);

    batch_begin(s);
    batch_circle(s, c.s.x, c.s.y, 34.0f * pulse);
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    fill_solid(d, s->color, 12);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    batch_begin(s);
    batch_circle(s, c.s.x, c.s.y, 9.0f * pulse);
    fill_solid(d, COL_WHITE, 210);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);
}

static void draw_rings(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    static const float radii[5] = {150.0f, 185.0f, 222.0f, 258.0f, 292.0f};
    static const float tilt_x[5] = {0.55f, 0.92f, -0.68f, 1.33f, -0.35f};
    static const float tilt_z[5] = {-0.35f, 0.20f, 0.62f, -0.48f, 0.90f};
    static const uint32_t ring_col[5] = {COL_ACCENT, 0, COL_SECOND,
                                         COL_ACCENT, COL_SECOND};
    static const float ring_width[5] = {1.2f, 1.8f, 2.4f, 1.5f, 1.0f};
    lv_fpoint_t electrons[5];

    for (int r = 0; r < 5; r++) {
        lv_fpoint_t pts[HOLO_RING_SEG + 1];
        uint32_t c = ring_col[r] ? ring_col[r] : s->color;
        float phase = s->t * (0.35f + r * 0.17f);
        float ea = s->t * (1.6f + r * 0.4f) + r * 2.1f;
        vec3_t ev = v3(cosf(ea) * radii[r], 0.0f, sinf(ea) * radii[r]);

        for (int i = 0; i <= HOLO_RING_SEG; i++) {
            float a = 2.0f * HOLO_PI * i / HOLO_RING_SEG + phase;
            vec3_t v = v3(cosf(a) * radii[r], 0.0f, sinf(a) * radii[r]);

            v = rot3(v, s->yaw * 0.85f, tilt_x[r], tilt_z[r]);
            v.x += HOLO_CORE_X;
            v.y += HOLO_CORE_Y;
            pts[i] = project(v).s;
        }

        ev = rot3(ev, s->yaw * 0.85f, tilt_x[r], tilt_z[r]);
        ev.x += HOLO_CORE_X;
        ev.y += HOLO_CORE_Y;
        electrons[r] = project(ev).s;

        batch_begin(s);
        batch_poly(s, pts, HOLO_RING_SEG + 1);
        lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, c, 150, ring_width[r]);
        batch_submit(s, d);
    }

    batch_begin(s);
    for (int r = 0; r < 5; r++)
        batch_circle(s, electrons[r].x, electrons[r].y, 8.0f);
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    fill_solid(d, s->color, 40);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    batch_begin(s);
    for (int r = 0; r < 5; r++)
        batch_circle(s, electrons[r].x, electrons[r].y, 2.5f);
    fill_solid(d, COL_WHITE, 220);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    draw_tick_ring(s, d);
}

static void draw_scan(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    float y = fmodf(s->t * 78.0f, HOLO_H + 80.0f) - 40.0f;
    lv_fpoint_t band[4] = {
        {0, y}, {HOLO_W, y}, {HOLO_W, y + 2.0f}, {0, y + 2.0f}
    };
    proj_t c = project(v3(HOLO_CORE_X, HOLO_CORE_Y, 0.0f));
    float phase = fmodf(s->t * 0.8f, 1.0f);
    float radius = 70.0f + phase * 250.0f;
    lv_opa_t pulse = (lv_opa_t)(90.0f * (1.0f - phase));

    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);

    batch_begin(s);
    batch_poly(s, band, 4);
    fill_solid(d, s->color, 80);
    lv_draw_vector_dsc_set_stroke_opa(d, LV_OPA_TRANSP);
    batch_submit(s, d);

    batch_begin(s);
    batch_circle(s, c.s.x, c.s.y, radius);
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, s->color, pulse, 2.2f);
    batch_submit(s, d);

    {
        float a = s->t * 1.1f;
        lv_fpoint_t p0 = c.s;
        lv_fpoint_t p1 = {c.s.x + cosf(a) * 760.0f,
                          c.s.y + sinf(a) * 760.0f};

        batch_begin(s);
        batch_line(s, p0, p1);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, s->color, 60, 1.4f);
        batch_submit(s, d);
    }
}

static void draw_hud(holo_scene_t *s, lv_draw_vector_dsc_t *d)
{
    const float m = 22.0f;
    const float l = 38.0f;
    lv_fpoint_t corners[8][2] = {
        {{m, m + l}, {m, m}}, {{m, m}, {m + l, m}},
        {{HOLO_W - m - l, m}, {HOLO_W - m, m}},
        {{HOLO_W - m, m}, {HOLO_W - m, m + l}},
        {{HOLO_W - m, HOLO_H - m - l}, {HOLO_W - m, HOLO_H - m}},
        {{HOLO_W - m, HOLO_H - m}, {HOLO_W - m - l, HOLO_H - m}},
        {{m + l, HOLO_H - m}, {m, HOLO_H - m}},
        {{m, HOLO_H - m}, {m, HOLO_H - m - l}},
    };

    batch_begin(s);
    for (int i = 0; i < 8; i++)
        batch_line(s, corners[i][0], corners[i][1]);
    lv_draw_vector_dsc_set_blend_mode(d, LV_VECTOR_BLEND_ADDITIVE);
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, s->color, 110, 1.6f);
    batch_submit(s, d);

    batch_begin(s);
    for (int i = 0; i < 10; i++) {
        float y = 110.0f + i * 36.0f;
        float len = (i % 2) ? 10.0f : 6.0f;
        lv_fpoint_t l0 = {8.0f, y};
        lv_fpoint_t l1 = {8.0f + len, y};
        lv_fpoint_t r0 = {HOLO_W - 8.0f, y};
        lv_fpoint_t r1 = {HOLO_W - 8.0f - len, y};

        batch_line(s, l0, l1);
        batch_line(s, r0, r1);
    }
    lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
    stroke_solid(d, s->color, 45, 1.0f);
    batch_submit(s, d);

    for (int k = 0; k < 2; k++) {
        lv_fpoint_t pts[37];
        float cx = k ? 72.0f : HOLO_W - 72.0f;
        float cy = k ? HOLO_H - 76.0f : 76.0f;
        float r = k ? 26.0f : 34.0f;
        float start = s->t * (k ? -1.3f : 1.0f);

        for (int i = 0; i <= 36; i++) {
            float a = start + 5.4f * i / 36.0f;
            pts[i].x = cx + cosf(a) * r;
            pts[i].y = cy + sinf(a) * r;
        }

        batch_begin(s);
        batch_poly(s, pts, 37);
        lv_draw_vector_dsc_set_fill_opa(d, LV_OPA_TRANSP);
        stroke_solid(d, k ? COL_SECOND : s->color, 150,
                     k ? 1.8f : 2.6f);
        batch_submit(s, d);
    }
}

static void holo_draw_cb(lv_event_t *e)
{
    holo_scene_t *s = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_vector_dsc_t *d = lv_draw_vector_dsc_create(layer);

    lv_draw_vector_dsc_set_fill_units(d, LV_VECTOR_FILL_UNITS_USER_SPACE_ON_USE);
    lv_draw_vector_dsc_identity(d);

    uint32_t start = lv_tick_get();

    if (s->layers & HOLO_L_STARS)
        draw_stars(s, d);
    if (s->layers & HOLO_L_FLOOR)
        draw_floor(s, d);
    if (s->layers & HOLO_L_BEAM)
        draw_beam(s, d);
    draw_core(s, d);
    if (s->layers & HOLO_L_RINGS)
        draw_rings(s, d);
    if (s->layers & HOLO_L_SCAN)
        draw_scan(s, d);
    if (s->layers & HOLO_L_HUD)
        draw_hud(s, d);

    lv_draw_vector(d);
    lv_draw_vector_dsc_delete(d);

    s->draw_ms = lv_tick_get() - start;
    s->frames++;
    if (lv_tick_get() - s->report_tick > 2000) {
        LV_LOG_USER("holo draw %ums, %u frames, layers=0x%02x",
                    s->draw_ms, s->frames, s->layers);
        s->frames = 0;
        s->report_tick = lv_tick_get();
    }
}

static void holo_tick(lv_timer_t *timer)
{
    holo_scene_t *s = lv_timer_get_user_data(timer);
    uint32_t now = lv_tick_get();
    float dt = (now - s->last_tick) / 1000.0f;

    if (dt > 0.20f)
        dt = 0.20f;
    s->last_tick = now;
    s->t += dt;
    s->yaw = s->t * 0.62f;
    s->pitch = 0.28f + sinf(s->t * 0.37f) * 0.52f;
    s->roll = sinf(s->t * 0.23f) * 0.22f;

    for (int i = 0; i < HOLO_STARS; i++) {
        s->star[i].z -= s->star_speed[i] * dt;
        if (s->star[i].z < -320.0f)
            star_spawn(s, i);
    }

    lv_obj_invalidate(s->obj);
}

static void holo_delete_cb(lv_event_t *e)
{
    holo_scene_t *s = lv_event_get_user_data(e);

    if (s->timer)
        lv_timer_delete(s->timer);
    if (s->path)
        lv_vector_path_delete(s->path);
    lv_free(s);
}

lv_obj_t *holo_scene_create(lv_obj_t *parent)
{
    holo_scene_t *s = lv_malloc_zeroed(sizeof(*s));
    lv_obj_t *obj;

    if (s == NULL)
        return NULL;

    s->color = 0x00e5ff;
    s->mode = 0;
    s->period = 33;
    s->running = true;
    s->seed = 0x51f15e5du;
    s->layers = HOLO_L_ALL;
    s->last_tick = lv_tick_get();
    s->report_tick = s->last_tick;
    s->path = lv_vector_path_create(LV_VECTOR_PATH_QUALITY_MEDIUM);
    if (s->path == NULL) {
        lv_free(s);
        return NULL;
    }

    for (int i = 0; i < HOLO_STARS; i++) {
        star_spawn(s, i);
        s->star[i].z = -320.0f + rnd(s) * 2100.0f;
    }

    obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_pos(obj, 0, 0);
    lv_obj_set_size(obj, lv_pct(100), lv_pct(100));
    lv_obj_set_user_data(obj, s);
    lv_obj_add_event_cb(obj, holo_draw_cb, LV_EVENT_DRAW_MAIN, s);
    lv_obj_add_event_cb(obj, holo_delete_cb, LV_EVENT_DELETE, s);

    s->obj = obj;
    s->timer = lv_timer_create(holo_tick, s->period, s);
    return obj;
}

static holo_scene_t *scene_get(lv_obj_t *obj)
{
    return obj ? lv_obj_get_user_data(obj) : NULL;
}

void holo_scene_set_running(lv_obj_t *obj, bool running)
{
    holo_scene_t *s = scene_get(obj);

    if (s == NULL || s->running == running)
        return;

    s->running = running;
    if (running) {
        s->last_tick = lv_tick_get();
        lv_timer_resume(s->timer);
    } else {
        lv_timer_pause(s->timer);
    }
}

void holo_scene_set_period(lv_obj_t *obj, uint32_t period_ms)
{
    holo_scene_t *s = scene_get(obj);

    if (s == NULL)
        return;

    s->period = period_ms < 10 ? 10 : (period_ms > 200 ? 200 : period_ms);
    lv_timer_set_period(s->timer, s->period);
}

void holo_scene_set_color(lv_obj_t *obj, uint32_t rgb)
{
    holo_scene_t *s = scene_get(obj);

    if (s == NULL)
        return;

    s->color = rgb & 0xffffff;
    lv_obj_invalidate(s->obj);
}

void holo_scene_set_mode(lv_obj_t *obj, uint32_t mode)
{
    holo_scene_t *s = scene_get(obj);

    if (s == NULL)
        return;

    s->mode = mode ? 1 : 0;
    lv_obj_invalidate(s->obj);
}

void holo_scene_set_layers(lv_obj_t *obj, uint32_t layers)
{
    holo_scene_t *s = scene_get(obj);

    if (s == NULL)
        return;

    s->layers = layers & HOLO_L_ALL;
    lv_obj_invalidate(s->obj);
}
