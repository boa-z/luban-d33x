/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_lottie_support.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace tvg;

namespace artvg_lottie {

void log(const char * fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("[ARTVG_LOTTIE] ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    fflush(stdout);
}

bool env_on(const char * name, bool def)
{
    const char * v = getenv(name);
    if(!v || !v[0]) return def;
    return !(v[0] == '0' && v[1] == '\0');
}

void FallbackReport::fallback(const char * reason, const char * asset)
{
    if(active_) return;
    active_ = true;
    total_++;

    Counter * c = nullptr;
    for(uint32_t i = 0; i < count_; i++) {
        if(strcmp(counters_[i].name, reason) == 0) {
            c = &counters_[i];
            c->count++;
            break;
        }
    }
    if(!c && count_ < sizeof(counters_) / sizeof(counters_[0])) {
        c = &counters_[count_++];
        strncpy(c->name, reason, sizeof(c->name) - 1);
        c->name[sizeof(c->name) - 1] = '\0';
        c->count = 1;
    }
    log("fallback=cpu asset=%s reason=%s count=%u", asset, reason, c ? c->count : 0);
}

void FallbackReport::reset()
{
    *this = FallbackReport();
}

void FallbackReport::summary(char * out, size_t size) const
{
    if(!out || size == 0) return;
    out[0] = '\0';
    size_t off = 0;
    for(uint32_t i = 0; i < count_ && off < size; i++) {
        int n = snprintf(out + off, size - off, "%s%s:%u", i ? "," : "",
                         counters_[i].name, (unsigned)counters_[i].count);
        if(n < 0) break;
        off += (size_t)n;
    }
}

bool rect_shape(const RenderShape & rshape, float * min_x, float * min_y,
                float * max_x, float * max_y)
{
    const Array<PathCommand> & cmds = rshape.path.cmds;
    const Array<Point> & pts = rshape.path.pts;
    if(cmds.count != 5 || pts.count != 4) return false;
    if(cmds[0] != PathCommand::MoveTo || cmds[1] != PathCommand::LineTo ||
       cmds[2] != PathCommand::LineTo || cmds[3] != PathCommand::LineTo ||
       cmds[4] != PathCommand::Close) return false;

    float x1 = pts[0].x, y1 = pts[0].y, x2 = pts[0].x, y2 = pts[0].y;
    for(uint32_t i = 1; i < pts.count; i++) {
        if(pts[i].x < x1) x1 = pts[i].x;
        if(pts[i].y < y1) y1 = pts[i].y;
        if(pts[i].x > x2) x2 = pts[i].x;
        if(pts[i].y > y2) y2 = pts[i].y;
    }
    for(uint32_t i = 0; i < pts.count; i++) {
        bool on_x = fabsf(pts[i].x - x1) < 1e-3f || fabsf(pts[i].x - x2) < 1e-3f;
        bool on_y = fabsf(pts[i].y - y1) < 1e-3f || fabsf(pts[i].y - y2) < 1e-3f;
        if(!on_x || !on_y) return false;
    }
    *min_x = x1;
    *min_y = y1;
    *max_x = x2;
    *max_y = y2;
    return true;
}

bool rect_path(const RenderShape & rshape, float * min_x, float * min_y,
               float * max_x, float * max_y)
{
    const Array<PathCommand> & cmds = rshape.path.cmds;
    const Array<Point> & pts = rshape.path.pts;
    constexpr float eps = 1e-3f;

    if(cmds.count < 5 || pts.count == 0) return false;
    if(cmds[0] != PathCommand::MoveTo || cmds[cmds.count - 1] != PathCommand::Close) return false;

    Point corner[5];
    int count = 0;
    uint32_t p = 0;
    Point cur = pts[p++];
    corner[count++] = cur;

    for(uint32_t i = 1; i < cmds.count - 1; i++) {
        Point c1 = cur, c2 = cur, end;
        if(cmds[i] == PathCommand::LineTo) {
            if(p >= pts.count) return false;
            end = pts[p++];
        }
        else if(cmds[i] == PathCommand::CubicTo) {
            if(p + 2 >= pts.count) return false;
            c1 = pts[p++];
            c2 = pts[p++];
            end = pts[p++];
        }
        else return false;

        bool vertical = fabsf(end.x - cur.x) <= eps && fabsf(c1.x - cur.x) <= eps &&
                        fabsf(c2.x - cur.x) <= eps;
        bool horizontal = fabsf(end.y - cur.y) <= eps && fabsf(c1.y - cur.y) <= eps &&
                          fabsf(c2.y - cur.y) <= eps;
        if(!vertical && !horizontal) return false;

        cur = end;
        if(count == (int)(sizeof(corner) / sizeof(corner[0]))) return false;
        corner[count++] = cur;
    }
    if(p != pts.count) return false;

    if(count == 5) {
        if(fabsf(corner[4].x - corner[0].x) > eps ||
           fabsf(corner[4].y - corner[0].y) > eps) return false;
        count = 4;
    }
    if(count != 4) return false;

    float x1 = corner[0].x, y1 = corner[0].y, x2 = corner[0].x, y2 = corner[0].y;
    for(int i = 1; i < 4; i++) {
        if(corner[i].x < x1) x1 = corner[i].x;
        if(corner[i].y < y1) y1 = corner[i].y;
        if(corner[i].x > x2) x2 = corner[i].x;
        if(corner[i].y > y2) y2 = corner[i].y;
    }
    if(x2 - x1 <= eps || y2 - y1 <= eps) return false;

    for(int c = 0; c < 4; c++) {
        float cx = (c & 1) ? x2 : x1;
        float cy = (c & 2) ? y2 : y1;
        bool found = false;
        for(int i = 0; i < 4 && !found; i++) {
            found = fabsf(corner[i].x - cx) <= eps && fabsf(corner[i].y - cy) <= eps;
        }
        if(!found) return false;
    }

    *min_x = x1;
    *min_y = y1;
    *max_x = x2;
    *max_y = y2;
    return true;
}

void RectTracker::add(int x1, int y1, int x2, int y2)
{
    if(!valid_) {
        x1_ = x1;
        y1_ = y1;
        x2_ = x2;
        y2_ = y2;
        valid_ = true;
        return;
    }
    if(x1 < x1_) x1_ = x1;
    if(y1 < y1_) y1_ = y1;
    if(x2 > x2_) x2_ = x2;
    if(y2 > y2_) y2_ = y2;
}

void RectTracker::add_region(const RenderRegion & r)
{
    if(r.w <= 0 || r.h <= 0) return;
    add(r.x, r.y, r.x + r.w - 1, r.y + r.h - 1);
}

void RectTracker::add_region_padded(const RenderRegion & r)
{
    if(r.w <= 0 || r.h <= 0) return;
    add(r.x - 1, r.y - 1, r.x + r.w, r.y + r.h);
}

bool crop_box(const RenderRegion & paint, int tx, int ty, int tw, int th, int pad,
              bool vp_clipped, const RenderRegion & vp, CropBox * out)
{
    if(paint.w <= 0 || paint.h <= 0) return false;

    int x0 = paint.x - tx - pad;
    int y0 = paint.y - ty - pad;
    int x1 = paint.x + paint.w - tx + pad;
    int y1 = paint.y + paint.h - ty + pad;
    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > tw) x1 = tw;
    if(y1 > th) y1 = th;
    if(vp_clipped) {
        int vx0 = vp.x - tx;
        int vy0 = vp.y - ty;
        int vx1 = vp.x + vp.w - tx;
        int vy1 = vp.y + vp.h - ty;
        if(x0 < vx0) x0 = vx0;
        if(y0 < vy0) y0 = vy0;
        if(x1 > vx1) x1 = vx1;
        if(y1 > vy1) y1 = vy1;
    }
    if(x1 <= x0 || y1 <= y0) return false;

    out->x = x0;
    out->y = y0;
    out->w = x1 - x0;
    out->h = y1 - y0;
    return true;
}

}

#endif
