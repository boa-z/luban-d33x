/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_VECTOR && LV_USE_THORVG_INTERNAL

extern "C" {
#include "lv_artvg_stroke_expand.h"
}

#include "lv_artvg_stroke_expand_tvg.h"

#include "src/draw/lv_draw_vector_private.h"
#include "src/libs/thorvg/tvgSwCommon.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace tvg;

#define DASH_PATTERN_THRESHOLD 1.0f

/* ---------- lv_vector_path_t <-> SwOutline conversion ---------- */

static bool path_to_outline(const lv_vector_path_t *src, SwOutline &outline)
{
    const lv_vector_path_op_t *ops = (const lv_vector_path_op_t *)lv_array_front(&src->ops);
    const lv_fpoint_t *pts = (const lv_fpoint_t *)lv_array_front(&src->points);
    uint32_t op_size = lv_array_size(&src->ops);
    uint32_t pidx = 0;

    int32_t contour_start = -1;
    bool contour_closed = false;
    uint32_t ptIdx = 0;

    for (uint32_t i = 0; i < op_size; i++) {
        switch (ops[i]) {
        case LV_VECTOR_PATH_OP_MOVE_TO:
            if (contour_start >= 0 && ptIdx > (uint32_t)contour_start) {
                outline.cntrs.push(ptIdx - 1);
                outline.closed.push(contour_closed);
            }
            outline.pts.push({TO_SWCOORD(pts[pidx].x), TO_SWCOORD(pts[pidx].y)});
            outline.types.push(SW_CURVE_TYPE_POINT);
            contour_start = ptIdx;
            contour_closed = false;
            pidx += 1; ptIdx += 1;
            break;
        case LV_VECTOR_PATH_OP_LINE_TO:
            outline.pts.push({TO_SWCOORD(pts[pidx].x), TO_SWCOORD(pts[pidx].y)});
            outline.types.push(SW_CURVE_TYPE_POINT);
            pidx += 1; ptIdx += 1;
            break;
        case LV_VECTOR_PATH_OP_QUAD_TO:
            /* Convert quadratic to cubic for SwOutline compatibility */
            {
                const SwPoint &prev = outline.pts[outline.pts.count - 1];
                float px = TO_FLOAT(prev.x);
                float py = TO_FLOAT(prev.y);
                float qx1 = pts[pidx].x, qy1 = pts[pidx].y;
                float qx2 = pts[pidx + 1].x, qy2 = pts[pidx + 1].y;
                /* Quadratic-to-cubic: cp1 = prev + 2/3*(q1 - prev), cp2 = q2 + 2/3*(q1 - q2) */
                float cx1 = px + (2.0f / 3.0f) * (qx1 - px);
                float cy1 = py + (2.0f / 3.0f) * (qy1 - py);
                float cx2 = qx2 + (2.0f / 3.0f) * (qx1 - qx2);
                float cy2 = qy2 + (2.0f / 3.0f) * (qy1 - qy2);
                outline.pts.push({TO_SWCOORD(cx1), TO_SWCOORD(cy1)});
                outline.types.push(SW_CURVE_TYPE_CUBIC);
                outline.pts.push({TO_SWCOORD(cx2), TO_SWCOORD(cy2)});
                outline.types.push(SW_CURVE_TYPE_CUBIC);
                outline.pts.push({TO_SWCOORD(qx2), TO_SWCOORD(qy2)});
                outline.types.push(SW_CURVE_TYPE_POINT);
                pidx += 2; ptIdx += 3;
            }
            break;
        case LV_VECTOR_PATH_OP_CUBIC_TO:
            outline.pts.push({TO_SWCOORD(pts[pidx].x), TO_SWCOORD(pts[pidx].y)});
            outline.types.push(SW_CURVE_TYPE_CUBIC);
            outline.pts.push({TO_SWCOORD(pts[pidx + 1].x), TO_SWCOORD(pts[pidx + 1].y)});
            outline.types.push(SW_CURVE_TYPE_CUBIC);
            outline.pts.push({TO_SWCOORD(pts[pidx + 2].x), TO_SWCOORD(pts[pidx + 2].y)});
            outline.types.push(SW_CURVE_TYPE_POINT);
            pidx += 3; ptIdx += 3;
            break;
        case LV_VECTOR_PATH_OP_CLOSE:
            contour_closed = true;
            break;
        default:
            break;
        }
    }

    if (contour_start >= 0 && ptIdx > (uint32_t)contour_start) {
        outline.cntrs.push(ptIdx - 1);
        outline.closed.push(contour_closed);
    }

    return outline.pts.count > 0;
}

static uint32_t outline_vertex_count(const SwOutline &outline)
{
    uint32_t n = outline.pts.count;
    for (uint32_t ci = 0; ci < outline.cntrs.count; ci++) {
        n++;
    }
    return n;
}

static bool outline_to_path(const SwOutline &outline, lv_vector_path_t *dst)
{
    if (outline.pts.count == 0)
        return false;

    lv_vector_path_clear(dst);

    uint32_t start = 0;
    for (uint32_t ci = 0; ci < outline.cntrs.count; ci++) {
        uint32_t end = outline.cntrs[ci];
        if (end < start) continue;

        float x0 = TO_FLOAT(outline.pts[start].x);
        float y0 = TO_FLOAT(outline.pts[start].y);
        lv_fpoint_t p = {x0, y0};
        lv_vector_path_move_to(dst, &p);

        uint32_t i = start + 1;
        while (i <= end) {
            uint8_t type = outline.types[i];
            if (type == SW_CURVE_TYPE_CUBIC && i + 1 <= end) {
                if (i + 2 <= end) {
                    lv_fpoint_t c1 = {TO_FLOAT(outline.pts[i].x), TO_FLOAT(outline.pts[i].y)};
                    lv_fpoint_t c2 = {TO_FLOAT(outline.pts[i + 1].x), TO_FLOAT(outline.pts[i + 1].y)};
                    lv_fpoint_t ep = {TO_FLOAT(outline.pts[i + 2].x), TO_FLOAT(outline.pts[i + 2].y)};
                    lv_vector_path_cubic_to(dst, &c1, &c2, &ep);
                    i += 3;
                }
                else {
                    lv_fpoint_t c1 = {TO_FLOAT(outline.pts[i].x), TO_FLOAT(outline.pts[i].y)};
                    lv_fpoint_t c2 = {TO_FLOAT(outline.pts[i + 1].x), TO_FLOAT(outline.pts[i + 1].y)};
                    lv_fpoint_t ep = {x0, y0};
                    lv_vector_path_cubic_to(dst, &c1, &c2, &ep);
                    i += 2;
                }
                continue;
            }
            lv_fpoint_t pt = {TO_FLOAT(outline.pts[i].x), TO_FLOAT(outline.pts[i].y)};
            lv_vector_path_line_to(dst, &pt);
            i++;
        }

        /* All contours from strokeExportOutline are geometrically closed.
           Use CLOSE op — lv_path_to_artvg converts it to explicit line_to. */
        lv_vector_path_close(dst);

        start = end + 1;
    }

    return true;
}

/* ---------- Stroke expansion core ---------- */

static StrokeCap lv_cap_to_thorvg(lv_vector_stroke_cap_t cap)
{
    switch (cap) {
    case LV_VECTOR_STROKE_CAP_ROUND:  return StrokeCap::Round;
    case LV_VECTOR_STROKE_CAP_SQUARE: return StrokeCap::Square;
    default:                          return StrokeCap::Butt;
    }
}

static StrokeJoin lv_join_to_thorvg(lv_vector_stroke_join_t join)
{
    switch (join) {
    case LV_VECTOR_STROKE_JOIN_ROUND: return StrokeJoin::Round;
    case LV_VECTOR_STROKE_JOIN_BEVEL: return StrokeJoin::Bevel;
    default:                          return StrokeJoin::Miter;
    }
}

/* Expand a single outline (non-dash) through ThorVG stroke engine */
static bool expand_outline(const SwOutline &input, float width,
                           StrokeCap cap, StrokeJoin join, float miter_limit,
                           SwMpool *mpool, SwOutline *&result)
{
    RenderStroke rstroke;
    rstroke.width = width;
    rstroke.cap = cap;
    rstroke.join = join;
    rstroke.miterlimit = miter_limit;

    RenderShape rshape = {};
    rshape.stroke = &rstroke;

    Matrix identity{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

    SwStroke *stroke = (SwStroke *)lv_zalloc(sizeof(SwStroke));
    if (!stroke) {
        rshape.stroke = nullptr;
        return false;
    }

    strokeReset(stroke, &rshape, identity);
    bool ok = strokeParseOutline(stroke, input);
    if (ok) {
        result = strokeExportOutline(stroke, mpool, 0);
        ok = (result != nullptr && result->pts.count > 0);
    }

    strokeFree(stroke);
    rshape.stroke = nullptr;
    return ok;
}

/* ---------- Dash helpers ---------- */

struct DashCtx {
    SwOutline *outline;
    float curLen;
    int32_t curIdx;
    Point ptStart;
    Point ptCur;
    float *pattern;
    uint32_t cnt;
    bool curOpGap;
    bool move;
};

static inline void _dash_end_contour(DashCtx &dash)
{
    if (dash.outline->pts.empty()) return;
    dash.outline->cntrs.push(dash.outline->pts.count - 1);
    dash.outline->closed.push(false);
}

static inline void _dash_move_to(DashCtx &dash, const Point &to)
{
    _dash_end_contour(dash);
    dash.outline->pts.push({TO_SWCOORD(to.x), TO_SWCOORD(to.y)});
    dash.outline->types.push(SW_CURVE_TYPE_POINT);
}

static inline void _dash_line_to(DashCtx &dash, const Point &to)
{
    dash.outline->pts.push({TO_SWCOORD(to.x), TO_SWCOORD(to.y)});
    dash.outline->types.push(SW_CURVE_TYPE_POINT);
}

static inline void _dash_cubic_to(DashCtx &dash, const Point &c1,
                                   const Point &c2, const Point &to)
{
    dash.outline->pts.push({TO_SWCOORD(c1.x), TO_SWCOORD(c1.y)});
    dash.outline->types.push(SW_CURVE_TYPE_CUBIC);
    dash.outline->pts.push({TO_SWCOORD(c2.x), TO_SWCOORD(c2.y)});
    dash.outline->types.push(SW_CURVE_TYPE_CUBIC);
    dash.outline->pts.push({TO_SWCOORD(to.x), TO_SWCOORD(to.y)});
    dash.outline->types.push(SW_CURVE_TYPE_POINT);
}

static inline float _point_dist(const Point &a, const Point &b)
{
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    return sqrtf(dx * dx + dy * dy);
}

static float _bezier_length(const Point &start, const Point &c1,
                             const Point &c2, const Point &end)
{
    float chord = _point_dist(start, end);
    float ctrl_dist = _point_dist(start, c1) + _point_dist(c1, c2) + _point_dist(c2, end);
    return (2.0f * chord + ctrl_dist) / 3.0f;
}

static float _bezier_speed(const Point &p0, const Point &p1,
                            const Point &p2, const Point &p3, float t)
{
    float t1 = 1.0f - t;
    float dx = 3.0f * (p1.x - p0.x) * t1 * t1
             + 6.0f * (p2.x - p1.x) * t1 * t
             + 3.0f * (p3.x - p2.x) * t * t;
    float dy = 3.0f * (p1.y - p0.y) * t1 * t1
             + 6.0f * (p2.y - p1.y) * t1 * t
             + 3.0f * (p3.y - p2.y) * t * t;
    return sqrtf(dx * dx + dy * dy);
}

/* Refine t using Newton-Raphson so that sub-bezier length ≈ target_len.
   t_init is the chord-length ratio estimate. */
static float _bezier_t_for_len(const Point &p0, const Point &p1,
                                const Point &p2, const Point &p3,
                                float target_len, float t_init)
{
    float t = t_init;
    for (int i = 0; i < 4; i++) {
        float t1 = 1.0f - t;
        Point q01 = {p0.x * t1 + p1.x * t, p0.y * t1 + p1.y * t};
        Point q12 = {p1.x * t1 + p2.x * t, p1.y * t1 + p2.y * t};
        Point q23 = {p2.x * t1 + p3.x * t, p2.y * t1 + p3.y * t};
        Point q012 = {q01.x * t1 + q12.x * t, q01.y * t1 + q12.y * t};
        Point q123 = {q12.x * t1 + q23.x * t, q12.y * t1 + q23.y * t};
        Point q_mid = {q012.x * t1 + q123.x * t, q012.y * t1 + q123.y * t};

        float cur_len = _bezier_length(p0, q01, q012, q_mid);
        float err = target_len - cur_len;
        if (fabsf(err) < 0.05f) break;

        float speed = _bezier_speed(p0, p1, p2, p3, t);
        if (speed < 0.001f) break;

        t += err / speed;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
    }
    return t;
}

static inline void _dash_advance_if_exhausted(DashCtx &dash, float len)
{
    if (dash.curLen < DASH_PATTERN_THRESHOLD && len > DASH_PATTERN_THRESHOLD) {
        dash.curIdx = (dash.curIdx + 1) % dash.cnt;
        dash.curLen = dash.pattern[dash.curIdx];
        dash.curOpGap = !dash.curOpGap;
    }
}

static void _dash_line_seg(DashCtx &dash, const Point &to)
{
    float len = _point_dist(dash.ptCur, to);

    if (len < 0.001f) {
        _dash_move_to(dash, dash.ptCur);
    }
    else if (len <= dash.curLen) {
        dash.curLen -= len;
        if (!dash.curOpGap) {
            if (dash.move) {
                _dash_move_to(dash, dash.ptCur);
                dash.move = false;
            }
            _dash_line_to(dash, to);
        }
    }
    else {
        while (len - dash.curLen > DASH_PATTERN_THRESHOLD) {
            float t = dash.curLen / len;
            Point mid = {
                dash.ptCur.x + t * (to.x - dash.ptCur.x),
                dash.ptCur.y + t * (to.y - dash.ptCur.y)
            };
            if (!dash.curOpGap) {
                if (dash.move) {
                    _dash_move_to(dash, dash.ptCur);
                    dash.move = false;
                }
                _dash_line_to(dash, mid);
            }
            dash.curIdx = (dash.curIdx + 1) % dash.cnt;
            dash.curLen = dash.pattern[dash.curIdx];
            dash.curOpGap = !dash.curOpGap;
            dash.ptCur = mid;
            len = _point_dist(dash.ptCur, to);
            dash.move = true;
        }
        dash.curLen -= len;
        if (!dash.curOpGap) {
            if (dash.move) {
                _dash_move_to(dash, dash.ptCur);
                dash.move = false;
            }
            _dash_line_to(dash, to);
        }
        _dash_advance_if_exhausted(dash, len);
    }
    dash.ptCur = to;
}

static void _dash_cubic_seg(DashCtx &dash, const Point &c1_in,
                             const Point &c2_in, const Point &to)
{
    Point c1 = c1_in, c2 = c2_in;
    float len = _bezier_length(dash.ptCur, c1, c2, to);

    if (len < 0.001f) {
        _dash_move_to(dash, dash.ptCur);
    }
    else if (len <= dash.curLen) {
        dash.curLen -= len;
        if (!dash.curOpGap) {
            if (dash.move) {
                _dash_move_to(dash, dash.ptCur);
                dash.move = false;
            }
            _dash_cubic_to(dash, c1, c2, to);
        }
    }
    else {
        while ((len - dash.curLen) > DASH_PATTERN_THRESHOLD) {
            float t = _bezier_t_for_len(dash.ptCur, c1, c2, to,
                                         dash.curLen, dash.curLen / len);
            float t1 = 1.0f - t;

            Point p01 = {dash.ptCur.x * t1 + c1.x * t, dash.ptCur.y * t1 + c1.y * t};
            Point p12 = {c1.x * t1 + c2.x * t, c1.y * t1 + c2.y * t};
            Point p23 = {c2.x * t1 + to.x * t, c2.y * t1 + to.y * t};
            Point p012 = {p01.x * t1 + p12.x * t, p01.y * t1 + p12.y * t};
            Point p123 = {p12.x * t1 + p23.x * t, p12.y * t1 + p23.y * t};
            Point split_pt = {p012.x * t1 + p123.x * t, p012.y * t1 + p123.y * t};

            if (!dash.curOpGap) {
                if (dash.move) {
                    _dash_move_to(dash, dash.ptCur);
                    dash.move = false;
                }
                _dash_cubic_to(dash, p01, p012, split_pt);
            }
            dash.curIdx = (dash.curIdx + 1) % dash.cnt;
            dash.curLen = dash.pattern[dash.curIdx];
            dash.curOpGap = !dash.curOpGap;
            dash.ptCur = split_pt;
            c1 = p123; c2 = p23;
            len = _bezier_length(split_pt, p123, p23, to);
            dash.move = true;
        }
        dash.curLen -= len;
        if (!dash.curOpGap) {
            if (dash.move) {
                _dash_move_to(dash, dash.ptCur);
                dash.move = false;
            }
            _dash_cubic_to(dash, c1, c2, to);
        }
        _dash_advance_if_exhausted(dash, len);
    }
    dash.ptCur = to;
}

static void _dash_close_seg(DashCtx &dash)
{
    _dash_line_seg(dash, dash.ptStart);
}

/* Generate dash-split SwOutline from the original path outline */
static bool gen_dash_outline(const SwOutline &src, const float *pattern,
                              uint32_t cnt, float offset,
                              SwOutline &dst)
{
    if (cnt == 0 || src.pts.count == 0)
        return false;

    DashCtx dash;
    memset(&dash, 0, sizeof(dash));
    dash.outline = &dst;
    dash.pattern = const_cast<float *>(pattern);
    dash.cnt = cnt;

    float total_len = 0.0f;
    for (uint32_t i = 0; i < cnt; i++)
        total_len += pattern[i];
    bool isOdd = (cnt % 2 != 0);
    if (isOdd) total_len *= 2;

    uint32_t offIdx = 0;
    if (fabsf(offset) > 0.001f) {
        offset = fmodf(offset, total_len);
        if (offset < 0) offset += total_len;
        for (uint32_t i = 0; i < cnt * (1 + (uint32_t)isOdd); i++, offIdx++) {
            float cur = pattern[i % cnt];
            if (offset < cur) break;
            offset -= cur;
        }
    }

    uint32_t start = 0;
    Point first_pt = {0, 0};
    bool has_first = false;

    for (uint32_t ci = 0; ci < src.cntrs.count; ci++) {
        uint32_t end = src.cntrs[ci];
        bool closed = src.closed.count > ci ? src.closed[ci] : false;

        if (end < start) continue;

        Point pt0 = {TO_FLOAT(src.pts[start].x), TO_FLOAT(src.pts[start].y)};
        dash.curIdx = offIdx % dash.cnt;
        dash.curLen = dash.pattern[dash.curIdx] - offset;
        dash.curOpGap = offIdx % 2;
        dash.ptStart = dash.ptCur = pt0;
        dash.move = true;
        first_pt = pt0;
        has_first = true;

        uint32_t i = start + 1;
        while (i <= end) {
            uint8_t type = src.types[i];
            if (type == SW_CURVE_TYPE_CUBIC && i + 2 <= end) {
                Point c1 = {TO_FLOAT(src.pts[i].x), TO_FLOAT(src.pts[i].y)};
                Point c2 = {TO_FLOAT(src.pts[i + 1].x), TO_FLOAT(src.pts[i + 1].y)};
                Point ep = {TO_FLOAT(src.pts[i + 2].x), TO_FLOAT(src.pts[i + 2].y)};
                _dash_cubic_seg(dash, c1, c2, ep);
                i += 3;
                continue;
            }
            Point p = {TO_FLOAT(src.pts[i].x), TO_FLOAT(src.pts[i].y)};
            _dash_line_seg(dash, p);
            i++;
        }

        if (closed && has_first)
            _dash_close_seg(dash);

        start = end + 1;
    }

    _dash_end_contour(dash);
    return dst.pts.count > 0;
}



static bool tvg_outline_end(SwOutline &outline)
{
    if (outline.pts.empty()) return false;
    outline.cntrs.push(outline.pts.count - 1);
    outline.closed.push(false);
    return false;
}

static bool tvg_outline_begin(SwOutline &outline)
{
    if (outline.pts.empty()) return false;
    outline.cntrs.push(outline.pts.count - 1);
    outline.closed.push(false);
    outline.pts.push(outline.pts[outline.cntrs.last()]);
    outline.types.push(SW_CURVE_TYPE_POINT);
    return false;
}

static bool tvg_outline_move_to(SwOutline &outline, const Point *to,
                                const Matrix &transform, bool closed)
{
    if (!closed) tvg_outline_end(outline);
    outline.pts.push(mathTransform(to, transform));
    outline.types.push(SW_CURVE_TYPE_POINT);
    return false;
}

static void tvg_outline_line_to(SwOutline &outline, const Point *to, const Matrix &transform)
{
    outline.pts.push(mathTransform(to, transform));
    outline.types.push(SW_CURVE_TYPE_POINT);
}

static void tvg_outline_cubic_to(SwOutline &outline, const Point *ctrl1, const Point *ctrl2,
                                 const Point *to, const Matrix &transform)
{
    outline.pts.push(mathTransform(ctrl1, transform));
    outline.types.push(SW_CURVE_TYPE_CUBIC);
    outline.pts.push(mathTransform(ctrl2, transform));
    outline.types.push(SW_CURVE_TYPE_CUBIC);
    outline.pts.push(mathTransform(to, transform));
    outline.types.push(SW_CURVE_TYPE_POINT);
}

static bool tvg_outline_close(SwOutline &outline)
{
    static const char *close_env = getenv("LV_ARTVG_LOTTIE_STROKECLOSE");
    uint32_t i = outline.cntrs.count > 0 ? outline.cntrs.last() + 1 : 0;
    if (outline.pts.count == i) return false;
    outline.pts.push(outline.pts[i]);
    if (!close_env || close_env[0] != '0' || close_env[1] != '\0')
        outline.types.push(SW_CURVE_TYPE_POINT);
    outline.cntrs.push(outline.pts.count - 1);
    outline.closed.push(true);
    return true;
}

static bool rshape_to_outline(const RenderShape &rshape, const Matrix &transform,
                              SwOutline &outline)
{
    const PathCommand *cmds = rshape.path.cmds.data;
    uint32_t cmd_cnt = rshape.path.cmds.count;
    const Point *pts = rshape.path.pts.data;
    uint32_t pts_cnt = rshape.path.pts.count;

    if (cmd_cnt == 0 || pts_cnt == 0) return false;

    bool closed = false;
    while (cmd_cnt-- > 0) {
        switch (*cmds) {
        case PathCommand::Close:
            if (!closed) closed = tvg_outline_close(outline);
            break;
        case PathCommand::MoveTo:
            closed = tvg_outline_move_to(outline, pts, transform, closed);
            ++pts;
            break;
        case PathCommand::LineTo:
            if (closed) closed = tvg_outline_begin(outline);
            tvg_outline_line_to(outline, pts, transform);
            ++pts;
            break;
        case PathCommand::CubicTo:
            if (closed) closed = tvg_outline_begin(outline);
            tvg_outline_cubic_to(outline, pts, pts + 1, pts + 2, transform);
            pts += 3;
            break;
        }
        ++cmds;
    }
    if (!closed) tvg_outline_end(outline);
    return outline.pts.count > 0;
}

static void outline_copy(const SwOutline &src, SwOutline &dst)
{
    uint32_t pts_cnt = src.pts.count;
    dst.pts.reserve(pts_cnt);
    dst.types.reserve(pts_cnt);
    dst.cntrs.reserve(src.cntrs.count);
    dst.closed.reserve(src.closed.count);
    for (uint32_t i = 0; i < pts_cnt; i++) {
        dst.pts.push(src.pts[i]);
        dst.types.push(src.types[i]);
    }
    for (uint32_t i = 0; i < src.cntrs.count; i++) dst.cntrs.push(src.cntrs[i]);
    for (uint32_t i = 0; i < src.closed.count; i++) dst.closed.push(src.closed[i]);
}

bool lv_artvg_stroke_expand_shape(const RenderShape &rshape, const Matrix &transform,
                                  SwOutline &outline)
{
    static const char *dbg_env = getenv("LV_ARTVG_LOTTIE_STROKEDBG");
    const bool dbg = dbg_env && dbg_env[0] && dbg_env[0] != '0';
    const char *fail = nullptr;

    if (!rshape.stroke || rshape.stroke->width <= 0.0f) fail = "no-stroke";
    else if (rshape.path.cmds.count == 0 || rshape.path.pts.count == 0) fail = "empty-path";
    if (fail) {
        if (dbg) fprintf(stderr, "[STROKE_EXPAND] fail=%s cmds=%u pts=%u\n", fail,
                         rshape.path.cmds.count, rshape.path.pts.count);
        return false;
    }

    SwMpool *mpool = mpoolInit(1);
    if (!mpool) {
        if (dbg) fprintf(stderr, "[STROKE_EXPAND] fail=mpool\n");
        return false;
    }

    SwOutline local;
    SwOutline *shape_outline = nullptr;
    bool dash_stroking = false;
    bool trimmed = rshape.strokeTrim();

    if (rshape.stroke->dashCnt > 0 || trimmed) {
        shape_outline = swShapeGenDashOutline(&rshape, transform, trimmed, mpool, 0);
        dash_stroking = true;
    }
    else if (rshape_to_outline(rshape, transform, local)) {
        shape_outline = &local;
    }

    bool ok = false;
    uint32_t src_pts = shape_outline ? shape_outline->pts.count : 0;
    uint32_t out_pts = 0, out_cntrs = 0;
    if (shape_outline && shape_outline->pts.count > 0) {
        SwStroke *stroke = (SwStroke *)lv_zalloc(sizeof(SwStroke));
        if (!stroke) {
            if (dbg) fprintf(stderr, "[STROKE_EXPAND] fail=stroke-alloc\n");
        }
        else {
            strokeReset(stroke, &rshape, transform);
            if (strokeParseOutline(stroke, *shape_outline)) {
                SwOutline *result = strokeExportOutline(stroke, mpool, 0);
                if(result) {
                    out_pts = result->pts.count;
                    out_cntrs = result->cntrs.count;
                }
                if (result && outline_vertex_count(*result) <= LV_ARTVG_STROKE_MAX_VERTS) {
                    outline_copy(*result, outline);
                    ok = true;
                }
            }
            else {
                fail = "parse";
            }
            strokeFree(stroke);
        }
    }
    else {
        fail = "outline";
    }

    if (dbg && !ok) {
        fprintf(stderr, "[STROKE_EXPAND] fail=%s cmds=%u pts=%u width=%.2f dash=%u trim=%d "
                "src_pts=%u out_pts=%u out_cntrs=%u\n",
                fail ? fail : (out_pts ? "verts" : "export"),
                rshape.path.cmds.count, rshape.path.pts.count,
                rshape.stroke ? rshape.stroke->width : 0.0f,
                rshape.stroke ? rshape.stroke->dashCnt : 0, (int)trimmed,
                src_pts, out_pts, out_cntrs);
    }

    if (dash_stroking) mpoolRetDashOutline(mpool, 0);
    mpoolTerm(mpool);
    return ok;
}

/* ---------- Public API ---------- */

extern "C" {

bool lv_artvg_stroke_expand(const lv_vector_path_t *src,
                             const lv_vector_stroke_dsc_t *stroke_dsc,
                             lv_vector_path_t *dst)
{
    if (!src || !stroke_dsc || !dst)
        return false;

    if (stroke_dsc->width <= 0.0f || stroke_dsc->opa <= LV_OPA_TRANSP)
        return false;

    uint32_t src_ops = lv_array_size(&src->ops);
    if (src_ops == 0)
        return true; /* empty path, dst stays empty */

    SwOutline in_outline = {};
    if (!path_to_outline(src, in_outline))
        return true; /* empty outline */

    StrokeCap cap = lv_cap_to_thorvg((lv_vector_stroke_cap_t)stroke_dsc->cap);
    StrokeJoin join = lv_join_to_thorvg((lv_vector_stroke_join_t)stroke_dsc->join);
    float miter_limit = (float)stroke_dsc->miter_limit;

    SwMpool *mpool = mpoolInit(1);
    if (!mpool) return false;

    bool ok = false;

    uint32_t dash_cnt = lv_array_size(&stroke_dsc->dash_pattern);
    float *dash_pattern = nullptr;
    bool has_dash = false;

    if (dash_cnt > 0) {
        dash_pattern = (float *)lv_malloc(sizeof(float) * dash_cnt);
        if (dash_pattern) {
            const float *src_dash = (const float *)lv_array_front(&stroke_dsc->dash_pattern);
            float dash_sum = 0.0f;
            for (uint32_t i = 0; i < dash_cnt; i++) {
                dash_pattern[i] = src_dash[i];
                dash_sum += dash_pattern[i];
            }
            has_dash = (dash_sum > DASH_PATTERN_THRESHOLD);
        }
    }

    if (has_dash) {
        SwOutline dash_outline = {};

        /* Dash offset is not stored in stroke_dsc, use 0 */
        if (gen_dash_outline(in_outline, dash_pattern, dash_cnt, 0.0f, dash_outline)) {
            SwOutline *result = nullptr;
            if (expand_outline(dash_outline, stroke_dsc->width, cap, join,
                               miter_limit, mpool, result)) {
                if (outline_vertex_count(*result) <= LV_ARTVG_STROKE_MAX_VERTS) {
                    ok = outline_to_path(*result, dst);
                }
            }
        }
    }
    else {
        SwOutline *result = nullptr;
        if (expand_outline(in_outline, stroke_dsc->width, cap, join,
                           miter_limit, mpool, result)) {
            if (outline_vertex_count(*result) <= LV_ARTVG_STROKE_MAX_VERTS) {
                ok = outline_to_path(*result, dst);
            }
        }
    }

    if (dash_pattern) lv_free(dash_pattern);
    mpoolTerm(mpool);
    return ok;
}

} /* extern "C" */

#endif /* LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_VECTOR && LV_USE_THORVG_INTERNAL */
