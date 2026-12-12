/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_DRAW_ARTVG_UTILS_H
#define LV_DRAW_ARTVG_UTILS_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"
#include <math.h>
#include <stdbool.h>
#include <float.h>

#if LV_USE_DRAW_ARTVG
#if LV_USE_MPP_DEC
#include "lv_mpp_dec.h"
#endif
#define MATH_PI  3.14159265358979323846f
#define MATH_HALF_PI 1.57079632679489661923f
#define MATH_TWO_PI 6.28318530717958647692f
#define DEG_TO_RAD 0.017453292519943295769236907684886f
#define RAD_TO_DEG 57.295779513082320876798154814105f
#define LV_ARTVG_PATH_ARC_MAGIC         0.55191502449351f
#define PATH_ARC_MAGIC  LV_ARTVG_PATH_ARC_MAGIC

#define MATH_TANF(x) tanf(x)
#define MATH_SINF(x) sinf(x)
#define MATH_COSF(x) cosf(x)
#define MATH_ASINF(x) asinf(x)
#define MATH_ACOSF(x) acosf(x)
#define MATH_FABSF(x) fabsf(x)
#define MATH_SQRTF(x) sqrtf(x)

#define MATH_RADIANS(deg) ((deg) * DEG_TO_RAD)
#define MATH_DEGREES(rad) ((rad) * RAD_TO_DEG)
#define SIGN(x) (math_zero(x) ? 0 : ((x) > 0 ? 1 : -1))

static inline bool math_zero(float a)
{
    return (fabsf(a) < FLT_EPSILON);
}

static inline bool math_equal(float a, float b)
{
    return math_zero(a - b);
}

int lv_artvg_drm_disp_buf_check(const uint8_t *data);

int lv_artvg_drm_disp_buf_fd(const uint8_t *data);

unsigned int lv_artvg_drm_disp_buf_phy_addr(const uint8_t *data);

enum mpp_buf_type lv_artvg_drm_disp_buf_type(void);

bool artvg_dst_fmt_supported(lv_color_format_t cf);

bool artvg_src_fmt_supported(lv_color_format_t cf);

enum mpp_pixel_format lv_fmt_to_mpp_fmt(lv_color_format_t cf);

int lv_artvg_mpp_buf_init(struct mpp_buf *buf,
                          const lv_draw_buf_t *draw_buf);

void lv_artvg_mpp_buf_set_crop(struct mpp_buf *buf,
                                const lv_area_t *clip_area);

int lv_artvg_mpp_buf_init_layer(struct mpp_buf *buf,
                                const lv_draw_buf_t *draw_buf,
                                const lv_area_t *draw_area,
                                const lv_area_t *layer_area);

void lv_artvg_mpp_buf_deinit(struct mpp_buf *buf);

bool lv_artvg_draw_buf_supported(const lv_draw_buf_t *draw_buf);

bool lv_artvg_blend_mode_supported(lv_blend_mode_t mode);

artvg_pixel_op_t lv_blend_mode_to_artvg_blend(lv_blend_mode_t mode);

/* Color conversion */
static inline uint32_t lv_color_to_argb8888(lv_color_t color, lv_opa_t opa)
{
    return (((uint32_t)opa) << 24) | (((uint32_t)color.red) << 16) |
           (((uint32_t)color.green) << 8) | ((uint32_t)color.blue);
}

/* Gradient spread conversion: LV_GRAD_EXTEND -> artvg_gradient_spread_t */
static inline artvg_gradient_spread_t lv_grad_extend_to_spread(lv_grad_extend_t extend)
{
    switch(extend) {
        case LV_GRAD_EXTEND_PAD:
            return ARTVG_GRADIENT_SPREAD_PAD;
        case LV_GRAD_EXTEND_REPEAT:
            return ARTVG_GRADIENT_SPREAD_REPEAT;
        case LV_GRAD_EXTEND_REFLECT:
            return ARTVG_GRADIENT_SPREAD_REFLECT;
        default:
            return ARTVG_GRADIENT_SPREAD_PAD;
    }
}

/* Matrix helper: identity + translate */
static inline void lv_artvg_matrix_init_translate(artvg_matrix_t *matrix,
                                                   float tx, float ty)
{
    artvg_matrix_identity(matrix);
    artvg_matrix_translate(tx, ty, matrix);
}

/* Vector control initialization */
static inline artvg_vector_ctl_t lv_artvg_vctl_init(artvg_fill_rule_t rule)
{
    artvg_vector_ctl_t vctl = { .fill_rule = rule, .curve_flat_limit = 10 };
    return vctl;
}

/* Gradient initialization from lv_grad_dsc_t */
void lv_artvg_gradient_init(artvg_gradient_t *gradient,
                             const lv_grad_dsc_t *grad_dsc,
                             lv_color_t color,
                             int32_t offset_x, int32_t offset_y,
                             int32_t coords_w, int32_t coords_h,
                             uint8_t stops_opa);

/* Flush + cache cleanup for simple single-path renderers */
void lv_artvg_path_flush_and_cache(artvg_t *vg,
                                    lv_artvg_cache_t *cache,
                                    lv_artvg_path_t *lpath);

#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_DRAW_ARTVG_UTILS_H */
