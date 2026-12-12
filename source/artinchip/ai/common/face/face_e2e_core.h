// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_E2E_CORE_H
#define FACE_E2E_CORE_H

#include <stddef.h>
#include <stdint.h>

#define FR_YUNET_SIZE 320
#define FR_SFACE_SIZE 112
#define FR_YUNET_OUTPUTS 12
#define FR_EMBEDDING_SIZE 128

struct fr_face {
    float x;
    float y;
    float w;
    float h;
    float landmarks[10];
    float score;
    int valid;
};

int fr_nv16_to_bgr_nchw(const uint8_t *y_plane, const uint8_t *uv_plane,
                        int width, int height, float *output,
                        int output_width, int output_height);
int fr_rgb_to_bgr_nchw(const uint8_t *rgb, int width, int height,
                       float *output, int output_width, int output_height);
int fr_yunet_decode(const float *const outputs[FR_YUNET_OUTPUTS],
                    float score_threshold, float nms_threshold,
                    struct fr_face *best_face);
int fr_yunet_decode_all(const float *const outputs[FR_YUNET_OUTPUTS],
                        float score_threshold, float nms_threshold,
                        struct fr_face *faces, size_t capacity);
void fr_yunet_face_to_source(struct fr_face *face, int width, int height);
/* 1 when the five landmarks indicate the face looks at the camera:
 * yaw about 30 degrees or less, roll 25 degrees or less, nose between the
 * eye line and the mouth. Scale-invariant; 0 for NULL or degenerate input. */
int fr_face_is_frontal(const struct fr_face *face);
/* Pose measures used by fr_face_is_frontal(): nose offset along the eye line
 * divided by the eye distance (yaw), |tan| of the eye-line angle (roll), and
 * nose depth below the eye line as a fraction of the mouth depth (pitch).
 * Returns -1 for NULL or degenerate landmarks. */
int fr_face_pose(const struct fr_face *face, float *yaw, float *roll,
                 float *pitch);
int fr_align_nv16_to_rgb_nchw(const uint8_t *y_plane, const uint8_t *uv_plane,
                              int width, int height,
                              const struct fr_face *face, float *output);
int fr_align_bgr_nchw_to_rgb_nchw(const float *bgr_nchw,
                                  int width, int height,
                                  const struct fr_face *face, float *output);
int fr_align_rgb_to_rgb_nchw(const uint8_t *rgb, int width, int height,
                             const struct fr_face *face, float *output);
void fr_draw_nv16_box(uint8_t *y_plane, uint8_t *uv_plane,
                      int width, int height, const struct fr_face *face);
float fr_embedding_norm(const float *embedding, size_t count);
int fr_embedding_normalize(float *embedding, size_t count);

#endif
