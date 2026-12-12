// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
/* OpenCV-based NV16 preprocessing shared by the AI applications.
 * Frames are 4:2:2 semi-planar (NV16): a Y plane and an interleaved UV plane,
 * both with a row stride equal to the frame width. Results are written as
 * float NCHW planes, value = channel * scale + shift (channel in 0..255).
 * Built only when AI_PREPROCESS_OPENCV is defined (see preprocess.cmake). */
#ifndef AI_PREPROCESS_H
#define AI_PREPROCESS_H
#ifdef __cplusplus
extern "C" {
#endif

enum ai_yuv_range {
    AI_YUV_FULL = 0,     /* BT.601 full range:    R = Y + 1.402 (V-128)          */
    AI_YUV_LIMITED = 1,  /* BT.601 limited range: R = 1.164 (Y-16) + 1.596 (V-128) */
};
enum ai_channel_order { AI_ORDER_RGB = 0, AI_ORDER_BGR = 1 };

struct ai_tensor {
    float *data;          /* 3 planes of width * height floats */
    int width, height;
    enum ai_channel_order order;
    float scale, shift;
};

/* Bilinear resize of the whole frame to rw x rh, placed at (left, top) inside
 * the tensor; tensor pixels outside that rectangle are left untouched so the
 * caller can pre-fill letterbox padding. Returns 0 or -1. */
int ai_nv16_resize(const unsigned char *y, const unsigned char *uv, int w, int h,
                   enum ai_yuv_range range, int rw, int rh, int left, int top,
                   const struct ai_tensor *out);

/* Nearest-neighbour stretch of the whole frame to the tensor size; source
 * pixel = floor((dst + 0.5) * src_size / dst_size). Returns 0 or -1. */
int ai_nv16_resize_nearest(const unsigned char *y, const unsigned char *uv, int w, int h,
                           enum ai_yuv_range range, const struct ai_tensor *out);

/* Inverse-mapped affine warp: tensor(x, y) = frame(m[0]x + m[1]y + m[2],
 * m[3]x + m[4]y + m[5]). Only frame pixels inside the rectangle
 * (lx, ly, lw, lh) are read; samples outside it are black, or the nearest edge
 * pixel when `replicate` is set. `nearest` selects nearest-neighbour instead of
 * bilinear sampling. Returns 0 or -1. */
int ai_nv16_warp(const unsigned char *y, const unsigned char *uv, int w, int h,
                 enum ai_yuv_range range, const double m[6],
                 int lx, int ly, int lw, int lh, int nearest, int replicate,
                 const struct ai_tensor *out);

#ifdef __cplusplus
}
#endif
#endif
