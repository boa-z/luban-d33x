// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "ai_preprocess.h"
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace {
/* Limited-range BT.601 is mapped onto OpenCV's full-range YCrCb conversion in
 * 16-bit fixed point: Y' = 1.164 (Y - 16), C' = 128 + 1.1376 (C - 128), one
 * 8-bit level = kFix. Fractional bits avoid clipping Y' at 255 before chroma is
 * added; kFix = 257 makes the 16-bit saturation (65535) exactly level 255, so
 * the result is clipped to 0..255 like the reference. */
const double kLimitedY = 1.16438356, kLimitedC = 1.1376, kFix = 257;
/* Float rounding of value * scale must never exceed 255 * scale (OD rejects
 * inputs > 1): shrink the fixed-point scale by a negligible 1e-6. */
const double kFixScale = (1 - 1e-6) / kFix;

struct Scratch { cv::Mat y, uv, ch[2], ycc, rgb, f; };
thread_local Scratch scratch;

bool valid_frame(const unsigned char *y, const unsigned char *uv, int w, int h)
{
    return y && uv && w >= 2 && h >= 1 && !(w & 1);
}
bool valid_tensor(const ai_tensor *t)
{
    return t && t->data && t->width > 0 && t->height > 0;
}
/* scratch.y + scratch.uv (same size) -> scratch.rgb (RGB or BGR; 8UC3, or
 * 16UC3 fixed point for limited range). Returns the factor to one 8-bit level. */
double to_color(ai_yuv_range range, ai_channel_order order)
{
    Scratch &s = scratch;
    double unit = 1;
    if (range == AI_YUV_LIMITED) {
        unit = kFixScale;
        s.y.convertTo(s.y, CV_16U, kFix * kLimitedY, -16 * kFix * kLimitedY);
        s.uv.convertTo(s.uv, CV_16U, kFix * kLimitedC, 32768 - 128 * kFix * kLimitedC);
    }
    cv::split(s.uv, s.ch);  /* ch[0] = U (Cb), ch[1] = V (Cr) */
    cv::Mat in[3] = { s.y, s.ch[1], s.ch[0] };
    cv::merge(in, 3, s.ycc);
    cv::cvtColor(s.ycc, s.rgb, order == AI_ORDER_BGR ? cv::COLOR_YCrCb2BGR : cv::COLOR_YCrCb2RGB);
    return unit;
}
/* scratch.rgb -> tensor planes at (left, top). */
void to_tensor(const ai_tensor *t, int left, int top, double unit)
{
    Scratch &s = scratch;
    s.rgb.convertTo(s.f, CV_32FC3, t->scale * unit, t->shift);
    const cv::Rect roi(left, top, s.f.cols, s.f.rows);
    cv::Mat planes[3];
    for (int c = 0; c < 3; ++c)
        planes[c] = cv::Mat(t->height, t->width, CV_32F,
                            t->data + (size_t)c * t->width * t->height)(roi);
    cv::split(s.f, planes);  /* sizes match, so split writes into the views */
}
}  // namespace

extern "C" int ai_nv16_resize(const unsigned char *y, const unsigned char *uv, int w, int h,
                              ai_yuv_range range, int rw, int rh, int left, int top,
                              const ai_tensor *out)
{
    if (!valid_frame(y, uv, w, h) || !valid_tensor(out) || rw <= 0 || rh <= 0 || left < 0 ||
        top < 0 || left + rw > out->width || top + rh > out->height)
        return -1;
    try {
        const cv::Mat Y(h, w, CV_8UC1, const_cast<unsigned char *>(y));
        const cv::Mat UV(h, w / 2, CV_8UC2, const_cast<unsigned char *>(uv));
        cv::resize(Y, scratch.y, cv::Size(rw, rh), 0, 0, cv::INTER_LINEAR);
        cv::resize(UV, scratch.uv, cv::Size(rw, rh), 0, 0, cv::INTER_LINEAR);
        to_tensor(out, left, top, to_color(range, out->order));
        return 0;
    } catch (...) {
        return -1;
    }
}

extern "C" int ai_nv16_resize_nearest(const unsigned char *y, const unsigned char *uv, int w, int h,
                                      ai_yuv_range range, const ai_tensor *out)
{
    if (!valid_frame(y, uv, w, h) || !valid_tensor(out))
        return -1;
    try {
        const cv::Mat Y(h, w, CV_8UC1, const_cast<unsigned char *>(y));
        const cv::Mat UV(h, w / 2, CV_8UC2, const_cast<unsigned char *>(uv));
        const cv::Size size(out->width, out->height);
        cv::resize(Y, scratch.y, size, 0, 0, cv::INTER_NEAREST_EXACT);
        cv::resize(UV, scratch.uv, size, 0, 0, cv::INTER_NEAREST_EXACT);
        to_tensor(out, 0, 0, to_color(range, out->order));
        return 0;
    } catch (...) {
        return -1;
    }
}

extern "C" int ai_nv16_warp(const unsigned char *y, const unsigned char *uv, int w, int h,
                            ai_yuv_range range, const double m[6],
                            int lx, int ly, int lw, int lh, int nearest, int replicate,
                            const ai_tensor *out)
{
    if (!valid_frame(y, uv, w, h) || !valid_tensor(out) || !m)
        return -1;
    try {
        const cv::Rect lim = cv::Rect(lx, ly, lw, lh) & cv::Rect(0, 0, w, h);
        const cv::Size size(out->width, out->height);
        const cv::Scalar black_y(range == AI_YUV_LIMITED ? 16 : 0), black_uv(128, 128);
        if (lim.width <= 0 || lim.height <= 0) {
            scratch.y.create(size, CV_8UC1); scratch.y = black_y;
            scratch.uv.create(size, CV_8UC2); scratch.uv = black_uv;
        } else {
            const int ux0 = lim.x / 2, ux1 = (lim.x + lim.width + 1) / 2;
            const cv::Mat Y(h, w, CV_8UC1, const_cast<unsigned char *>(y));
            const cv::Mat UV(h, w / 2, CV_8UC2, const_cast<unsigned char *>(uv));
            /* Coordinates relative to the readable rectangle. A UV pair covers
             * luma columns 2k and 2k+1, so its centre is x = 2k + 0.5. */
            double my[6] = { m[0], m[1], m[2] - lim.x, m[3], m[4], m[5] - lim.y };
            double muv[6] = { m[0] / 2, m[1] / 2, m[2] / 2 - 0.25 - ux0, m[3], m[4], m[5] - lim.y };
            const int flags = (nearest ? cv::INTER_NEAREST : cv::INTER_LINEAR) | cv::WARP_INVERSE_MAP;
            const int border = replicate ? cv::BORDER_REPLICATE : cv::BORDER_CONSTANT;
            cv::warpAffine(Y(lim), scratch.y, cv::Mat(2, 3, CV_64F, my), size, flags, border, black_y);
            cv::warpAffine(UV(cv::Rect(ux0, lim.y, ux1 - ux0, lim.height)), scratch.uv,
                           cv::Mat(2, 3, CV_64F, muv), size, flags, border, black_uv);
        }
        to_tensor(out, 0, 0, to_color(range, out->order));
        return 0;
    } catch (...) {
        return -1;
    }
}
