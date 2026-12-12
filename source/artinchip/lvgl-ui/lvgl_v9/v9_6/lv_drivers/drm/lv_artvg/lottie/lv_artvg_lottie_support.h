/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Private helpers shared by the ArtVG Lottie engine modules: device-space
 * geometry, damage rectangle tracking and destination crop boxes. Nothing
 * here is part of a public interface.
 */

#ifndef LV_ARTVG_LOTTIE_SUPPORT_H
#define LV_ARTVG_LOTTIE_SUPPORT_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <ctime>

#include "src/libs/thorvg/tvgRender.h"

namespace artvg_lottie {

void log(const char * fmt, ...);

bool env_on(const char * name, bool def);

inline uint8_t mul_opacity(uint8_t a, uint8_t b)
{
    return (uint8_t)(((uint32_t)a * b + 0xff) >> 8);
}

inline uint64_t prof_now_us()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000);
}

class FallbackReport
{
public:
    void fallback(const char * reason, const char * asset);
    void reset();
    bool active() const { return active_; }
    uint32_t total() const { return total_; }
    const char * first_reason() const { return count_ ? counters_[0].name : ""; }
    void summary(char * out, size_t size) const;

private:
    struct Counter {
        char name[24];
        uint32_t count;
    };
    Counter counters_[8] = {};
    uint32_t count_ = 0;
    uint32_t total_ = 0;
    bool active_ = false;
};

inline void transform_point(const tvg::Matrix & m, float x, float y, float * ox, float * oy)
{
    *ox = x * m.e11 + y * m.e12 + m.e13;
    *oy = x * m.e21 + y * m.e22 + m.e23;
}

inline artvg_matrix_t to_artvg_matrix(const tvg::Matrix & m)
{
    artvg_matrix_t out;
    out.m[0][0] = m.e11;
    out.m[0][1] = m.e12;
    out.m[0][2] = m.e13;
    out.m[1][0] = m.e21;
    out.m[1][1] = m.e22;
    out.m[1][2] = m.e23;
    out.m[2][0] = m.e31;
    out.m[2][1] = m.e32;
    out.m[2][2] = m.e33;
    return out;
}

inline artvg_matrix_t paint_matrix(const tvg::Matrix & transform, bool device_path, int ox,
                                   int oy)
{
    artvg_matrix_t m;
    if(device_path) {
        m.m[0][0] = 1.0f; m.m[0][1] = 0.0f; m.m[0][2] = -(float)ox;
        m.m[1][0] = 0.0f; m.m[1][1] = 1.0f; m.m[1][2] = -(float)oy;
        m.m[2][0] = 0.0f; m.m[2][1] = 0.0f; m.m[2][2] = 1.0f;
    }
    else {
        m = to_artvg_matrix(transform);
        m.m[0][2] -= (float)ox;
        m.m[1][2] -= (float)oy;
    }
    return m;
}

bool rect_shape(const tvg::RenderShape & rshape, float * min_x, float * min_y,
                float * max_x, float * max_y);

bool rect_path(const tvg::RenderShape & rshape, float * min_x, float * min_y,
               float * max_x, float * max_y);

class RectTracker
{
public:
    void add(int x1, int y1, int x2, int y2);
    void add_region(const tvg::RenderRegion & r);
    void add_region_padded(const tvg::RenderRegion & r);
    void reset() { valid_ = false; }
    bool valid() const { return valid_; }
    void bounds(int * x1, int * y1, int * x2, int * y2) const
    {
        *x1 = x1_;
        *y1 = y1_;
        *x2 = x2_;
        *y2 = y2_;
    }

private:
    bool valid_ = false;
    int x1_ = 0, y1_ = 0, x2_ = 0, y2_ = 0;
};

struct CropBox {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

bool crop_box(const tvg::RenderRegion & paint, int tx, int ty, int tw, int th, int pad,
              bool vp_clipped, const tvg::RenderRegion & vp, CropBox * out);

inline tvg::RenderRegion intersect_region(const tvg::RenderRegion & a,
                                          const tvg::RenderRegion & b)
{
    tvg::RenderRegion out = {0, 0, 0, 0};
    if(a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return out;
    int x1 = a.x > b.x ? a.x : b.x;
    int y1 = a.y > b.y ? a.y : b.y;
    int x2 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int y2 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    if(x2 <= x1 || y2 <= y1) return out;
    out.x = x1;
    out.y = y1;
    out.w = x2 - x1;
    out.h = y2 - y1;
    return out;
}

}

#endif

#endif
