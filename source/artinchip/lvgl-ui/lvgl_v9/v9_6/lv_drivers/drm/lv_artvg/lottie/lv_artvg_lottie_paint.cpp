/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_lottie_paint.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include "lv_artvg_stroke_expand_tvg.h"

#include <algorithm>
#include <cmath>
#include <cfloat>
#include <map>
#include <utility>
#include <vector>

#include "src/libs/thorvg/tvgFill.h"

using namespace tvg;

namespace artvg_lottie {

namespace {

artvg_gradient_spread_t to_artvg_spread(FillSpread spread)
{
    switch(spread) {
        case FillSpread::Reflect: return ARTVG_GRADIENT_SPREAD_REFLECT;
        case FillSpread::Repeat: return ARTVG_GRADIENT_SPREAD_REPEAT;
        case FillSpread::Pad:
        default: return ARTVG_GRADIENT_SPREAD_PAD;
    }
}

}

bool stroke_visible(const RenderShape & rshape, uint8_t opacity)
{
    const RenderStroke * stroke = rshape.stroke;
    if(!stroke || stroke->width <= 0.0f) return false;
    if(fabsf(stroke->trim.begin - stroke->trim.end) < 1e-6f) return false;
    if(!stroke->fill && mul_opacity(opacity, stroke->color[3]) == 0) return false;
    return true;
}

uint32_t collapse_gradient(artvg_gradient_t * grad)
{
    uint32_t color = grad->colors[grad->count - 1];
    grad->count = 1;
    grad->colors[0] = color;
    grad->precision = ARTVG_GRADIENT_PRECISION_NONE;
    grad->spread = ARTVG_GRADIENT_SPREAD_NONE;
    return color;
}

bool PaintBuilder::build_gradient(ArtVgPaint * paint, const Fill * fill)
{
    auto linear = static_cast<const LinearGradient *>(fill);
    float x1, y1, x2, y2;
    if(linear->linear(&x1, &y1, &x2, &y2) != Result::Success) return false;

    const Fill::ColorStop * stops = nullptr;
    uint32_t count = fill->colorStops(&stops);
    if(count == 0 || !stops) return false;
    if(count > VLC_MAX_GRADIENT_STOPS) return false;

    uint8_t last = 0;
    for(uint32_t i = 0; i < count; i++) {
        float offset = stops[i].offset;
        if(offset < 0.0f) offset = 0.0f;
        if(offset > 1.0f) offset = 1.0f;
        uint8_t stop = (uint8_t)lroundf(offset * 255.0f);
        if(stop < last) stop = last;
        last = stop;
        paint->grad.stops[i] = stop;
        paint->grad.colors[i] = ((uint32_t)stops[i].a << 24) | ((uint32_t)stops[i].r << 16) |
                                ((uint32_t)stops[i].g << 8) | stops[i].b;
        if(stops[i].a < 255) paint->grad_translucent = true;
    }
    paint->grad.count = count;
    paint->grad.precision = ARTVG_GRADIENT_PRECISION_256;
    paint->grad.spread = to_artvg_spread(fill->spread());
    paint->grad_x1 = x1;
    paint->grad_y1 = y1;
    paint->grad_x2 = x2;
    paint->grad_y2 = y2;
    paint->fill_transform = fill->transform();
    paint->gradient = true;
    return true;
}

void PaintBuilder::release(ArtVgPaint * paint)
{
    if(paint->path && vg_) artvg_path_free(vg_, paint->path);
    paint->path = nullptr;
    paint->has_bounds = false;
}

bool PaintBuilder::build_path(ArtVgPaint * paint, const RenderShape & rshape)
{
    release(paint);

    const Array<PathCommand> & cmds = rshape.path.cmds;
    const Array<Point> & pts = rshape.path.pts;
    if(cmds.count == 0 || pts.count == 0) return true;

    artvg_path_t * path = artvg_path_allocate(vg_);
    if(!path) {
        artvg_lottie::log("build-path fail allocate cmds=%u pts=%u",
                          (unsigned)cmds.count, (unsigned)pts.count);
        return false;
    }

    bool ok = true;
    bool have_subpath = false;
    float start_x = 0.0f, start_y = 0.0f;
    float cur_x = 0.0f, cur_y = 0.0f;
    uint32_t pi = 0;

    for(uint32_t i = 0; i < cmds.count && ok; i++) {
        if(cmds[i] == PathCommand::MoveTo) {
            if(pi >= pts.count) { ok = false; break; }
            start_x = cur_x = pts[pi].x;
            start_y = cur_y = pts[pi].y;
            have_subpath = true;
            ok = artvg_path_move_to(vg_, path, cur_x, cur_y) == ARTVG_SUCCESS;
            pi++;
        }
        else if(cmds[i] == PathCommand::LineTo) {
            if(pi >= pts.count) { ok = false; break; }
            cur_x = pts[pi].x;
            cur_y = pts[pi].y;
            ok = artvg_path_line_to(vg_, path, cur_x, cur_y) == ARTVG_SUCCESS;
            pi++;
        }
        else if(cmds[i] == PathCommand::CubicTo) {
            if(pi + 2 >= pts.count) { ok = false; break; }
            ok = artvg_path_cubic_to(vg_, path,
                                     pts[pi].x, pts[pi].y,
                                     pts[pi + 1].x, pts[pi + 1].y,
                                     pts[pi + 2].x, pts[pi + 2].y) == ARTVG_SUCCESS;
            cur_x = pts[pi + 2].x;
            cur_y = pts[pi + 2].y;
            pi += 3;
        }
        else {
            if(have_subpath && (fabsf(cur_x - start_x) > 1e-6f || fabsf(cur_y - start_y) > 1e-6f)) {
                ok = artvg_path_line_to(vg_, path, start_x, start_y) == ARTVG_SUCCESS;
                cur_x = start_x;
                cur_y = start_y;
            }
        }
    }

    if(ok && have_subpath &&
       (fabsf(cur_x - start_x) > 1e-6f || fabsf(cur_y - start_y) > 1e-6f)) {
        ok = artvg_path_line_to(vg_, path, start_x, start_y) == ARTVG_SUCCESS;
    }
    if(ok) ok = artvg_path_finish(vg_, path) == ARTVG_SUCCESS;

    if(!ok) {
        artvg_lottie::log("build-path fail cmd=%u pts=%u pi=%u",
                          (unsigned)cmds.count, (unsigned)pts.count, (unsigned)pi);
        artvg_path_free(vg_, path);
        return false;
    }
    paint->path = path;
    paint->version++;
    paint->device_path = false;
    paint->rule = rshape.rule;
    paint->has_bounds = false;
    return true;
}

bool PaintBuilder::build_stroke(ArtVgTask * t)
{
    if(!t->rshape) return false;

    SwOutline outline;
    if(!lv_artvg_stroke_expand_shape(*t->rshape, t->transform, outline)) {
        artvg_lottie::log("build-stroke fail expand cmds=%u pts=%u width=%.3f",
                          (unsigned)t->rshape->path.cmds.count,
                          (unsigned)t->rshape->path.pts.count,
                          t->rshape->stroke ? (double)t->rshape->stroke->width : 0.0);
        return false;
    }
    if(outline.pts.count == 0) return true;

    ArtVgPaint * p = &t->stroke;
    release(p);

    artvg_path_t * path = artvg_path_allocate(vg_);
    if(!path) {
        artvg_lottie::log("build-stroke fail allocate outline_pts=%u",
                          (unsigned)outline.pts.count);
        return false;
    }

    bool ok = true;
    float min_x = FLT_MAX, min_y = FLT_MAX, max_x = -FLT_MAX, max_y = -FLT_MAX;
    uint32_t count = outline.pts.count;

    for(uint32_t i = 0; i < count; i++) {
        float x = TO_FLOAT(outline.pts[i].x);
        float y = TO_FLOAT(outline.pts[i].y);
        if(x < min_x) min_x = x;
        if(y < min_y) min_y = y;
        if(x > max_x) max_x = x;
        if(y > max_y) max_y = y;
    }

    uint32_t start = 0;
    for(uint32_t ci = 0; ci < outline.cntrs.count && ok; ci++) {
        uint32_t end = outline.cntrs[ci];
        if(end < start) continue;

        float sx = TO_FLOAT(outline.pts[start].x);
        float sy = TO_FLOAT(outline.pts[start].y);
        float cx = sx, cy = sy;
        ok = artvg_path_move_to(vg_, path, sx, sy) == ARTVG_SUCCESS;

        uint32_t i = start + 1;
        while(i <= end && ok) {
            if(outline.types[i] == SW_CURVE_TYPE_CUBIC && i + 2 <= end) {
                ok = artvg_path_cubic_to(vg_, path,
                                         TO_FLOAT(outline.pts[i].x), TO_FLOAT(outline.pts[i].y),
                                         TO_FLOAT(outline.pts[i + 1].x), TO_FLOAT(outline.pts[i + 1].y),
                                         TO_FLOAT(outline.pts[i + 2].x), TO_FLOAT(outline.pts[i + 2].y)) == ARTVG_SUCCESS;
                cx = TO_FLOAT(outline.pts[i + 2].x);
                cy = TO_FLOAT(outline.pts[i + 2].y);
                i += 3;
            }
            else {
                ok = artvg_path_line_to(vg_, path, TO_FLOAT(outline.pts[i].x),
                                        TO_FLOAT(outline.pts[i].y)) == ARTVG_SUCCESS;
                cx = TO_FLOAT(outline.pts[i].x);
                cy = TO_FLOAT(outline.pts[i].y);
                i++;
            }
        }
        if(ok && (fabsf(cx - sx) > 1e-6f || fabsf(cy - sy) > 1e-6f)) {
            ok = artvg_path_line_to(vg_, path, sx, sy) == ARTVG_SUCCESS;
        }
        start = end + 1;
    }

    if(ok) ok = artvg_path_finish(vg_, path) == ARTVG_SUCCESS;
    if(!ok) {
        artvg_lottie::log("build-stroke fail encode outline_pts=%u cntrs=%u",
                          (unsigned)outline.pts.count, (unsigned)outline.cntrs.count);
        artvg_path_free(vg_, path);
        return false;
    }

    p->path = path;
    p->device_path = true;
    p->rule = FillRule::Winding;
    p->bounds_x1 = min_x;
    p->bounds_y1 = min_y;
    p->bounds_x2 = max_x;
    p->bounds_y2 = max_y;
    p->has_bounds = true;
    return true;
}

namespace {

constexpr float kCancelEps = 1e-3f;

bool pt_near(const Point & a, const Point & b)
{
    return fabsf(a.x - b.x) <= kCancelEps && fabsf(a.y - b.y) <= kCancelEps;
}

float poly_area(const std::vector<Point> & p)
{
    float a = 0.0f;
    for(size_t i = 0; i < p.size(); i++) {
        const Point & q0 = p[i];
        const Point & q1 = p[(i + 1) % p.size()];
        a += q0.x * q1.y - q1.x * q0.y;
    }
    return a * 0.5f;
}

struct CancelEdge {
    int x1, y1, x2, y2;
    bool operator<(const CancelEdge & o) const
    {
        if(x1 != o.x1) return x1 < o.x1;
        if(y1 != o.y1) return y1 < o.y1;
        if(x2 != o.x2) return x2 < o.x2;
        return y2 < o.y2;
    }
    bool operator==(const CancelEdge & o) const
    {
        return x1 == o.x1 && y1 == o.y1 && x2 == o.x2 && y2 == o.y2;
    }
};

std::vector<CancelEdge> poly_edges(const std::vector<Point> & p)
{
    std::vector<CancelEdge> edges;
    size_t n = p.size();
    edges.reserve(n);
    for(size_t i = 0; i < n; i++) {
        const Point & a = p[i];
        const Point & b = p[(i + 1) % n];
        int ax = (int)lroundf(a.x * 1000.0f);
        int ay = (int)lroundf(a.y * 1000.0f);
        int bx = (int)lroundf(b.x * 1000.0f);
        int by = (int)lroundf(b.y * 1000.0f);
        if(ax > bx || (ax == bx && ay > by)) {
            std::swap(ax, bx);
            std::swap(ay, by);
        }
        edges.push_back({ax, ay, bx, by});
    }
    std::sort(edges.begin(), edges.end());
    return edges;
}

struct CancelContour {
    std::vector<Point> raw;
    std::vector<Point> poly;
    bool line_only = true;
    bool closed = false;
    bool usable = false;
};

struct CancelGroup {
    std::vector<size_t> positive;
    std::vector<size_t> negative;
};

bool canceling_bbox(const RenderShape * rshape, const Matrix & xf,
                    float & min_x, float & min_y, float & max_x, float & max_y)
{
    if(!rshape) return false;
    const auto & cmds = rshape->path.cmds;
    const auto & pts = rshape->path.pts;
    if(cmds.count == 0 || pts.count == 0) return false;

    std::vector<CancelContour> contours;
    CancelContour cur;
    uint32_t pi = 0;
    auto flush = [&]() {
        if(cur.poly.size() >= 2 && pt_near(cur.poly.front(), cur.poly.back()))
            cur.poly.pop_back();
        if(cur.raw.size() >= 2) {
            cur.usable = cur.closed && cur.line_only && cur.poly.size() >= 3;
            contours.push_back(std::move(cur));
        }
        cur = CancelContour();
    };

    for(uint32_t i = 0; i < cmds.count; i++) {
        switch(cmds[i]) {
            case PathCommand::MoveTo:
                flush();
                if(pi >= pts.count) return false;
                cur.raw.push_back(pts[pi]);
                cur.poly.push_back(pts[pi]);
                pi++;
                break;
            case PathCommand::LineTo:
                if(pi >= pts.count) return false;
                cur.raw.push_back(pts[pi]);
                cur.poly.push_back(pts[pi]);
                pi++;
                break;
            case PathCommand::CubicTo:
                if(pi + 2 >= pts.count) return false;
                cur.raw.push_back(pts[pi]);
                cur.raw.push_back(pts[pi + 1]);
                cur.raw.push_back(pts[pi + 2]);
                if(cur.poly.empty() || !pt_near(pts[pi], cur.poly.back()) ||
                   !pt_near(pts[pi + 1], pts[pi + 2]))
                    cur.line_only = false;
                cur.poly.push_back(pts[pi + 2]);
                pi += 3;
                break;
            case PathCommand::Close:
                cur.closed = true;
                flush();
                break;
            default:
                break;
        }
    }
    flush();
    if(contours.empty()) return false;

    std::map<std::vector<CancelEdge>, CancelGroup> groups;
    for(size_t i = 0; i < contours.size(); i++) {
        const auto & c = contours[i];
        if(!c.usable) continue;
        float a = poly_area(c.poly);
        if(fabsf(a) <= 1e-6f) continue;
        auto & g = groups[poly_edges(c.poly)];
        (a > 0 ? g.positive : g.negative).push_back(i);
    }

    std::vector<bool> drop(contours.size(), false);
    size_t dropped = 0;
    for(auto & kv : groups) {
        auto & pos = kv.second.positive;
        auto & neg = kv.second.negative;
        size_t n = std::min(pos.size(), neg.size());
        for(size_t j = 0; j < n; j++) {
            drop[pos[j]] = true;
            drop[neg[j]] = true;
            dropped += 2;
        }
    }
    if(dropped == 0) return false;

    bool first = true;
    for(size_t i = 0; i < contours.size(); i++) {
        if(drop[i]) continue;
        for(const auto & q : contours[i].raw) {
            float x, y;
            transform_point(xf, q.x, q.y, &x, &y);
            if(first) {
                min_x = max_x = x;
                min_y = max_y = y;
                first = false;
            }
            else {
                if(x < min_x) min_x = x;
                if(y < min_y) min_y = y;
                if(x > max_x) max_x = x;
                if(y > max_y) max_y = y;
            }
        }
    }
    return !first;
}

}

RenderRegion PaintBuilder::region(const ArtVgTask * t, const ArtVgPaint & p,
                                  int target_w, int target_h) const
{
    RenderRegion r = {0, 0, 0, 0};
    if(!t || !p.path) return r;

    float min_x = 0.0f, min_y = 0.0f, max_x = 0.0f, max_y = 0.0f;
    if(p.has_bounds) {
        min_x = p.bounds_x1;
        min_y = p.bounds_y1;
        max_x = p.bounds_x2;
        max_y = p.bounds_y2;
    }
    else {
        if(!t->rshape || t->rshape->path.pts.count == 0) return r;
        bool first = true;
        for(uint32_t i = 0; i < t->rshape->path.pts.count; i++) {
            float x, y;
            transform_point(t->transform, t->rshape->path.pts[i].x, t->rshape->path.pts[i].y,
                            &x, &y);
            if(first) {
                min_x = max_x = x;
                min_y = max_y = y;
                first = false;
            }
            else {
                if(x < min_x) min_x = x;
                if(y < min_y) min_y = y;
                if(x > max_x) max_x = x;
                if(y > max_y) max_y = y;
            }
        }
        if(first) return r;

        static const bool cancel = env_on("LV_ARTVG_LOTTIE_CANCEL_BBOX", true);
        if(cancel && !p.gradient &&
           (max_x - min_x) * (max_y - min_y) > (float)target_w * target_h * 0.8f) {
            float cx1 = min_x, cy1 = min_y, cx2 = max_x, cy2 = max_y;
            if(canceling_bbox(t->rshape, t->transform, cx1, cy1, cx2, cy2)) {
                min_x = cx1;
                min_y = cy1;
                max_x = cx2;
                max_y = cy2;
            }
        }
    }

    int x1 = (int)floorf(min_x);
    int y1 = (int)floorf(min_y);
    int x2 = (int)ceilf(max_x);
    int y2 = (int)ceilf(max_y);
    if(x1 < 0) x1 = 0;
    if(y1 < 0) y1 = 0;
    if(x2 > target_w) x2 = target_w;
    if(y2 > target_h) y2 = target_h;
    if(x2 <= x1 || y2 <= y1) return r;
    r.x = x1;
    r.y = y1;
    r.w = x2 - x1;
    r.h = y2 - y1;
    return r;
}

}

#endif
