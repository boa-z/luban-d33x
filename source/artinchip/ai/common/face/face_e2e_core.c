// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_e2e_core.h"
#ifdef AI_PREPROCESS_OPENCV
#include "ai_preprocess.h"
#endif

#include <math.h>
#include <string.h>

static float clampf(float value, float low, float high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

#ifndef AI_PREPROCESS_OPENCV
static void nv16_pixel_at(const uint8_t *y_plane, const uint8_t *uv_plane,
                          int width, int ix, int iy,
                          float *red, float *green, float *blue)
{
    int uvx = ix & ~1;
    float yy = (float)y_plane[iy * width + ix] - 16.0f;
    float uu = (float)uv_plane[iy * width + uvx] - 128.0f;
    float vv = (float)uv_plane[iy * width + uvx + 1] - 128.0f;

    if (yy < 0.0f)
        yy = 0.0f;
    *red = clampf(1.164f * yy + 1.596f * vv, 0.0f, 255.0f);
    *green = clampf(1.164f * yy - 0.392f * uu - 0.813f * vv, 0.0f, 255.0f);
    *blue = clampf(1.164f * yy + 2.017f * uu, 0.0f, 255.0f);
}

static void nv16_pixel(const uint8_t *y_plane, const uint8_t *uv_plane,
                       int width, int height, float x, float y,
                       float *red, float *green, float *blue)
{
    int ix = (int)floorf(clampf(x, 0.0f, (float)(width - 1)) + 0.5f);
    int iy = (int)floorf(clampf(y, 0.0f, (float)(height - 1)) + 0.5f);

    nv16_pixel_at(y_plane, uv_plane, width, ix, iy, red, green, blue);
}

int fr_nv16_to_bgr_nchw(const uint8_t *y_plane, const uint8_t *uv_plane,
                        int width, int height, float *output,
                        int output_width, int output_height)
{
    size_t plane;
    int ox, oy;

    if (!y_plane || !uv_plane || !output || width < 2 || height < 1 ||
        (width & 1) || output_width < 1 || output_height < 1)
        return -1;
    plane = (size_t)output_width * (size_t)output_height;
    for (oy = 0; oy < output_height; ++oy) {
        int iy = ((2 * oy + 1) * height) / (2 * output_height);

        for (ox = 0; ox < output_width; ++ox) {
            int ix = ((2 * ox + 1) * width) / (2 * output_width);
            float r, g, b;
            size_t i = (size_t)oy * output_width + ox;

            nv16_pixel_at(y_plane, uv_plane, width, ix, iy, &r, &g, &b);
            output[i] = b;
            output[plane + i] = g;
            output[2 * plane + i] = r;
        }
    }
    return 0;
}
#else
int fr_nv16_to_bgr_nchw(const uint8_t *y_plane, const uint8_t *uv_plane,
                        int width, int height, float *output,
                        int output_width, int output_height)
{
    /* Same nearest stretch (source = floor((dst + 0.5) * src / dst)) through
     * common/preprocess (OpenCV); BT.601 limited range, BGR planes in 0..255. */
    const struct ai_tensor tensor = { output, output_width, output_height,
                                      AI_ORDER_BGR, 1.0f, 0.0f };
    return ai_nv16_resize_nearest(y_plane, uv_plane, width, height,
                                  AI_YUV_LIMITED, &tensor);
}
#endif

int fr_rgb_to_bgr_nchw(const uint8_t *rgb, int width, int height,
                       float *output, int output_width, int output_height)
{
    size_t plane;
    int ox, oy;

    if (!rgb || !output || width < 1 || height < 1 ||
        output_width < 1 || output_height < 1)
        return -1;
    plane = (size_t)output_width * (size_t)output_height;
    for (oy = 0; oy < output_height; ++oy) {
        int iy = ((2 * oy + 1) * height) / (2 * output_height);
        for (ox = 0; ox < output_width; ++ox) {
            int ix = ((2 * ox + 1) * width) / (2 * output_width);
            const uint8_t *pixel = rgb + ((size_t)iy * width + ix) * 3U;
            size_t index = (size_t)oy * output_width + ox;
            output[index] = pixel[2];
            output[plane + index] = pixel[1];
            output[2U * plane + index] = pixel[0];
        }
    }
    return 0;
}

static float intersection_over_union(const struct fr_face *a,
                                     const struct fr_face *b)
{
    float left = fmaxf(a->x, b->x);
    float top = fmaxf(a->y, b->y);
    float right = fminf(a->x + a->w, b->x + b->w);
    float bottom = fminf(a->y + a->h, b->y + b->h);
    float intersection = fmaxf(0.0f, right - left) * fmaxf(0.0f, bottom - top);
    float area = a->w * a->h + b->w * b->h - intersection;
    return area > 0.0f ? intersection / area : 0.0f;
}

int fr_yunet_decode_all(const float *const outputs[FR_YUNET_OUTPUTS],
                        float score_threshold, float nms_threshold,
                        struct fr_face *faces, size_t capacity)
{
    static const int strides[3] = {8, 16, 32};
    struct fr_face candidates[256];
    unsigned char suppressed[256] = {0};
    int count = 0;
    int level, i, j;
    size_t result_count = 0;

    if (!outputs || (!faces && capacity > 0U))
        return -1;
    if (capacity == 0U)
        return 0;
    memset(faces, 0, capacity * sizeof(*faces));
    for (level = 0; level < 3; ++level) {
        int side = FR_YUNET_SIZE / strides[level];
        int cells = side * side;
        if (!outputs[level] || !outputs[3 + level] || !outputs[6 + level] ||
            !outputs[9 + level])
            return -1;
        for (i = 0; i < cells && count < (int)(sizeof(candidates) / sizeof(candidates[0])); ++i) {
            float score = sqrtf(fmaxf(0.0f, outputs[level][i] * outputs[3 + level][i]));
            const float *box = outputs[6 + level] + i * 4;
            const float *landmarks = outputs[9 + level] + i * 10;
            struct fr_face *face;
            int row, col, point;
            if (score < score_threshold)
                continue;
            face = &candidates[count++];
            col = i % side;
            row = i / side;
            face->w = expf(box[2]) * strides[level];
            face->h = expf(box[3]) * strides[level];
            face->x = (col + box[0]) * strides[level] - face->w * 0.5f;
            face->y = (row + box[1]) * strides[level] - face->h * 0.5f;
            for (point = 0; point < 5; ++point) {
                face->landmarks[2 * point] = (col + landmarks[2 * point]) * strides[level];
                face->landmarks[2 * point + 1] = (row + landmarks[2 * point + 1]) * strides[level];
            }
            face->score = score;
            face->valid = 1;
        }
    }
    for (i = 0; i < count; ++i)
        for (j = i + 1; j < count; ++j)
            if (candidates[j].score > candidates[i].score) {
                struct fr_face tmp = candidates[i];
                candidates[i] = candidates[j];
                candidates[j] = tmp;
            }
    for (i = 0; i < count; ++i) {
        if (suppressed[i])
            continue;
        if (result_count < capacity)
            faces[result_count++] = candidates[i];
        for (j = i + 1; j < count; ++j) {
            if (!suppressed[j] &&
                intersection_over_union(&candidates[i], &candidates[j]) > nms_threshold)
                suppressed[j] = 1;
        }
        if (result_count == capacity)
            break;
    }
    return (int)result_count;
}

int fr_yunet_decode(const float *const outputs[FR_YUNET_OUTPUTS],
                    float score_threshold, float nms_threshold,
                    struct fr_face *best_face)
{
    if (!best_face)
        return -1;
    return fr_yunet_decode_all(outputs, score_threshold, nms_threshold,
                               best_face, 1U);
}

void fr_yunet_face_to_source(struct fr_face *face, int width, int height)
{
    float sx = (float)width / FR_YUNET_SIZE;
    float sy = (float)height / FR_YUNET_SIZE;
    int i;
    if (!face)
        return;
    face->x *= sx;
    face->w *= sx;
    face->y *= sy;
    face->h *= sy;
    for (i = 0; i < 5; ++i) {
        face->landmarks[2 * i] *= sx;
        face->landmarks[2 * i + 1] *= sy;
    }
}
/* Thresholds for fr_face_is_frontal(). Landmarks are YuNet's right eye,
 * left eye, nose tip, right and left mouth corners. Distances are measured
 * along the eye line (yaw) and across it (pitch), so roll does not leak in.
 * Nose offset / eye distance is roughly 0.6 * tan(yaw): 0.35 ~ 30 degrees.
 * The ArcFace template used for alignment gives 0 and about 0.50. */
#define FR_FRONTAL_MAX_YAW_RATIO 0.35f
#define FR_FRONTAL_MAX_ROLL_TAN 0.466f /* tan(25 degrees) */
#define FR_FRONTAL_MIN_PITCH 0.20f
#define FR_FRONTAL_MAX_PITCH 0.85f

int fr_face_pose(const struct fr_face *face, float *yaw, float *roll,
                 float *pitch)
{
    const float *p;
    float ex, ey, eye, ux, uy, mx, my, nose_x, nose_y, mouth_x, mouth_y;
    float mouth_down;

    if (!face || !yaw || !roll || !pitch)
        return -1;
    p = face->landmarks;
    ex = p[2] - p[0];
    ey = p[3] - p[1];
    eye = sqrtf(ex * ex + ey * ey);
    if (!(eye > 1.0f) || !isfinite(eye))
        return -1;
    ux = ex / eye;
    uy = ey / eye;
    if (ux < 0.0f) {           /* keep the across-axis pointing down the face */
        ux = -ux;
        uy = -uy;
    }
    mx = 0.5f * (p[0] + p[2]);
    my = 0.5f * (p[1] + p[3]);
    nose_x = p[4] - mx;
    nose_y = p[5] - my;
    mouth_x = 0.5f * (p[6] + p[8]) - mx;
    mouth_y = 0.5f * (p[7] + p[9]) - my;
    mouth_down = mouth_y * ux - mouth_x * uy;
    if (!(mouth_down > 0.0f))
        return -1;
    *yaw = (nose_x * ux + nose_y * uy) / eye;
    *roll = fabsf(ux) > 0.0f ? fabsf(uy / ux) : INFINITY;
    *pitch = (nose_y * ux - nose_x * uy) / mouth_down;
    return 0;
}

int fr_face_is_frontal(const struct fr_face *face)
{
    float yaw, roll, pitch;

    if (fr_face_pose(face, &yaw, &roll, &pitch) < 0)
        return 0;
    return fabsf(yaw) <= FR_FRONTAL_MAX_YAW_RATIO &&
           roll <= FR_FRONTAL_MAX_ROLL_TAN &&
           pitch >= FR_FRONTAL_MIN_PITCH && pitch <= FR_FRONTAL_MAX_PITCH;
}

static int similarity_transform(const float src[10], float matrix[6])
{
    static const float dst[10] = {
        38.2946f, 51.6963f, 73.5318f, 51.5014f, 56.0252f,
        71.7366f, 41.5493f, 92.3655f, 70.7299f, 92.2041f,
    };
    float sx = 0, sy = 0, dx = 0, dy = 0, a = 0, b = 0, denom = 0;
    int i;
    for (i = 0; i < 5; ++i) {
        sx += src[2 * i]; sy += src[2 * i + 1];
        dx += dst[2 * i]; dy += dst[2 * i + 1];
    }
    sx /= 5; sy /= 5; dx /= 5; dy /= 5;
    for (i = 0; i < 5; ++i) {
        float x = src[2 * i] - sx, y = src[2 * i + 1] - sy;
        float u = dst[2 * i] - dx, v = dst[2 * i + 1] - dy;
        a += x * u + y * v;
        b += x * v - y * u;
        denom += x * x + y * y;
    }
    if (denom < 1e-6f)
        return -1;
    a /= denom; b /= denom;
    matrix[0] = a; matrix[1] = -b; matrix[2] = dx - a * sx + b * sy;
    matrix[3] = b; matrix[4] = a; matrix[5] = dy - b * sx - a * sy;
    return 0;
}

int fr_align_nv16_to_rgb_nchw(const uint8_t *y_plane, const uint8_t *uv_plane,
                              int width, int height,
                              const struct fr_face *face, float *output)
{
    float m[6], determinant;
    size_t plane = FR_SFACE_SIZE * FR_SFACE_SIZE;
    int x, y;
    if (!y_plane || !uv_plane || !face || !face->valid || !output ||
        similarity_transform(face->landmarks, m) < 0)
        return -1;
    determinant = m[0] * m[4] - m[1] * m[3];
    if (fabsf(determinant) < 1e-8f)
        return -1;
#ifndef AI_PREPROCESS_OPENCV
    for (y = 0; y < FR_SFACE_SIZE; ++y) {
        for (x = 0; x < FR_SFACE_SIZE; ++x) {
            float tx = x - m[2], ty = y - m[5];
            float sx = (m[4] * tx - m[1] * ty) / determinant;
            float sy = (-m[3] * tx + m[0] * ty) / determinant;
            float r, g, b;
            size_t i = (size_t)y * FR_SFACE_SIZE + x;
            nv16_pixel(y_plane, uv_plane, width, height, sx, sy, &r, &g, &b);
            output[i] = r;
            output[plane + i] = g;
            output[2 * plane + i] = b;
        }
    }
    return 0;
#else
    {
        /* Same inverse similarity map, nearest sample with edge replication,
         * through common/preprocess (OpenCV); RGB planes in 0..255. */
        const struct ai_tensor tensor = { output, FR_SFACE_SIZE, FR_SFACE_SIZE,
                                          AI_ORDER_RGB, 1.0f, 0.0f };
        const double map[6] = {
            m[4] / determinant, -m[1] / determinant,
            -(m[4] * m[2] - m[1] * m[5]) / determinant,
            -m[3] / determinant, m[0] / determinant,
            -(-m[3] * m[2] + m[0] * m[5]) / determinant,
        };
        (void)plane; (void)x; (void)y;
        return ai_nv16_warp(y_plane, uv_plane, width, height, AI_YUV_LIMITED, map,
                            0, 0, width, height, 1, 1, &tensor);
    }
#endif
}

int fr_align_bgr_nchw_to_rgb_nchw(const float *bgr_nchw, int width, int height,
                                  const struct fr_face *face, float *output)
{
    float matrix[6], determinant;
    size_t plane = (size_t)width * (size_t)height;
    size_t out_plane = FR_SFACE_SIZE * FR_SFACE_SIZE;
    int x, y;

    if (!bgr_nchw || width < 1 || height < 1 || !face || !face->valid ||
        !output || similarity_transform(face->landmarks, matrix) < 0)
        return -1;
    determinant = matrix[0] * matrix[4] - matrix[1] * matrix[3];
    if (fabsf(determinant) < 1e-8f)
        return -1;
    for (y = 0; y < FR_SFACE_SIZE; ++y) {
        for (x = 0; x < FR_SFACE_SIZE; ++x) {
            float tx = x - matrix[2], ty = y - matrix[5];
            int sx = (int)floorf(clampf((matrix[4] * tx - matrix[1] * ty) /
                                        determinant, 0.0f, (float)(width - 1)) + 0.5f);
            int sy = (int)floorf(clampf((-matrix[3] * tx + matrix[0] * ty) /
                                        determinant, 0.0f, (float)(height - 1)) + 0.5f);
            size_t src = (size_t)sy * width + (size_t)sx;
            size_t dst = (size_t)y * FR_SFACE_SIZE + (size_t)x;
            output[dst] = bgr_nchw[2U * plane + src];
            output[out_plane + dst] = bgr_nchw[plane + src];
            output[2U * out_plane + dst] = bgr_nchw[src];
        }
    }
    return 0;
}

int fr_align_rgb_to_rgb_nchw(const uint8_t *rgb, int width, int height,
                             const struct fr_face *face, float *output)
{
    float matrix[6], determinant;
    size_t plane = FR_SFACE_SIZE * FR_SFACE_SIZE;
    int x, y;

    if (!rgb || width < 1 || height < 1 || !face || !face->valid || !output ||
        similarity_transform(face->landmarks, matrix) < 0)
        return -1;
    determinant = matrix[0] * matrix[4] - matrix[1] * matrix[3];
    if (fabsf(determinant) < 1e-8f)
        return -1;
    for (y = 0; y < FR_SFACE_SIZE; ++y) {
        for (x = 0; x < FR_SFACE_SIZE; ++x) {
            float tx = x - matrix[2], ty = y - matrix[5];
            float sx = (matrix[4] * tx - matrix[1] * ty) / determinant;
            float sy = (-matrix[3] * tx + matrix[0] * ty) / determinant;
            int ix = (int)floorf(clampf(sx, 0.0f, (float)(width - 1)) + 0.5f);
            int iy = (int)floorf(clampf(sy, 0.0f, (float)(height - 1)) + 0.5f);
            const uint8_t *pixel = rgb + ((size_t)iy * width + ix) * 3U;
            size_t index = (size_t)y * FR_SFACE_SIZE + x;
            output[index] = pixel[0];
            output[plane + index] = pixel[1];
            output[2U * plane + index] = pixel[2];
        }
    }
    return 0;
}

void fr_draw_nv16_box(uint8_t *y_plane, uint8_t *uv_plane,
                      int width, int height, const struct fr_face *face)
{
    int left, top, right, bottom, x, y;
    if (!y_plane || !uv_plane || !face || !face->valid || width < 2 || height < 1)
        return;
    left = (int)clampf(face->x, 0, width - 1);
    top = (int)clampf(face->y, 0, height - 1);
    right = (int)clampf(face->x + face->w, 0, width - 1);
    bottom = (int)clampf(face->y + face->h, 0, height - 1);
    for (x = left; x <= right; ++x) {
        y_plane[top * width + x] = y_plane[bottom * width + x] = 235;
        uv_plane[top * width + (x & ~1)] = uv_plane[bottom * width + (x & ~1)] = 16;
    }
    for (y = top; y <= bottom; ++y) {
        y_plane[y * width + left] = y_plane[y * width + right] = 235;
        uv_plane[y * width + (left & ~1)] = uv_plane[y * width + (right & ~1)] = 16;
    }
}

float fr_embedding_norm(const float *embedding, size_t count)
{
    float sum = 0.0f;
    size_t i;
    if (!embedding)
        return 0.0f;
    for (i = 0; i < count; ++i)
        sum += embedding[i] * embedding[i];
    return sqrtf(sum);
}

int fr_embedding_normalize(float *embedding, size_t count)
{
    float norm;
    size_t i;

    if (!embedding || count == 0U)
        return -1;
    for (i = 0U; i < count; ++i)
        if (!isfinite(embedding[i]))
            return -1;
    norm = fr_embedding_norm(embedding, count);
    if (!isfinite(norm) || norm < 1e-12f)
        return -1;
    for (i = 0U; i < count; ++i)
        embedding[i] /= norm;
    return 0;
}
