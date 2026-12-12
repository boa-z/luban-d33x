/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "artvg.h"
#include "mpp_ge.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#define S2_12_SCALE (1.0f / 4096.0f)
#define NORM_ERR(e) ((e) == ARTVG_SUCCESS ? 0 : -1)

struct mpp_ge {
	artvg_t *vg;
};

static void ge_dma_fd_to_mpp_buf(struct mpp_buf *buf, int dma_fd)
{
	memset(buf, 0, sizeof(*buf));
	buf->buf_type = MPP_DMA_BUF_FD;
	buf->format = MPP_FMT_ARGB_8888;
	buf->fd[0] = dma_fd;
	buf->fd[1] = -1;
	buf->fd[2] = -1;
}

static void ge_ctrl_to_artvg_ctrl(const struct ge_ctrl *ge_ctrl, artvg_ctrl_t *artvg_ctrl)
{
	artvg_ctrl->alpha_en         = ge_ctrl->alpha_en;
	artvg_ctrl->alpha_rules      = (artvg_alpha_blend_t)ge_ctrl->alpha_rules;
	artvg_ctrl->pixel_op         = ARTVG_PIXEL_OP_NONE;
	artvg_ctrl->src_alpha_mode   = (artvg_alpha_mode_t)ge_ctrl->src_alpha_mode;
	artvg_ctrl->src_global_alpha = (uint8_t)ge_ctrl->src_global_alpha;
	artvg_ctrl->dst_alpha_mode   = (artvg_alpha_mode_t)ge_ctrl->dst_alpha_mode;
	artvg_ctrl->dst_global_alpha = (uint8_t)ge_ctrl->dst_global_alpha;
	artvg_ctrl->color_key_en     = ge_ctrl->ck_en;
	artvg_ctrl->color_key_value  = ge_ctrl->ck_value;
	artvg_ctrl->output_dither    = ge_ctrl->dither_en ? ARTVG_DITHER_STANDARD : ARTVG_DITHER_OFF;
	artvg_ctrl->src_scan_order   = (artvg_scan_order_t)MPP_SCAN_ORDER_GET(ge_ctrl->flags);

	artvg_ctrl->src_recolor_value  = 0;
	artvg_ctrl->src_recolor_en     = 0;
	artvg_ctrl->blend_output_premul = 0;
	artvg_ctrl->src_premul_mode    = ARTVG_PRE_MUL_BY_COMPUTED_ALPHA;
	artvg_ctrl->dst_premul_mode    = ARTVG_PRE_MUL_BY_COMPUTED_ALPHA;
	artvg_ctrl->csc0_pos           = ARTVG_CSC0_BEFORE_FILL_COLOR;
}

static void ge_flags_to_blit_ctl(unsigned int flags, artvg_blit_ctl_t *blit_ctl)
{
	int flip_h = MPP_FLIP_H_GET(flags);
	int flip_v = MPP_FLIP_V_GET(flags);

	blit_ctl->rotate = (artvg_rotate_t)MPP_ROTATION_GET(flags);

	if (flip_h && flip_v)
		blit_ctl->mirror = ARTVG_MIRROR_BOTH;
	else if (flip_h)
		blit_ctl->mirror = ARTVG_MIRROR_HORIZONTAL;
	else if (flip_v)
		blit_ctl->mirror = ARTVG_MIRROR_VERTICAL;
	else
		blit_ctl->mirror = ARTVG_MIRROR_NONE;
}

struct mpp_ge *mpp_ge_open(void)
{
	struct mpp_ge *ge = calloc(1, sizeof(*ge));
	if (!ge)
		return NULL;

	ge->vg = artvg_create();
	if (!ge->vg) {
		free(ge);
		return NULL;
	}

	return ge;
}

void mpp_ge_close(struct mpp_ge *ge)
{
	if (!ge)
		return;
	artvg_destroy(ge->vg);
	free(ge);
}

enum ge_mode mpp_ge_get_mode(struct mpp_ge *ge)
{
	(void)ge;
	return GE_MODE_CMDQ;
}

int mpp_ge_add_dmabuf(struct mpp_ge *ge, int dma_fd)
{
	struct mpp_buf buf;

	if (!ge || !ge->vg)
		return -1;

	ge_dma_fd_to_mpp_buf(&buf, dma_fd);
	return artvg_add_dma_buf(ge->vg, &buf) == ARTVG_SUCCESS ? 0 : -1;
}

int mpp_ge_rm_dmabuf(struct mpp_ge *ge, int dma_fd)
{
	struct mpp_buf buf;

	if (!ge || !ge->vg)
		return -1;

	ge_dma_fd_to_mpp_buf(&buf, dma_fd);
	return artvg_remove_dma_buf(ge->vg, &buf) == ARTVG_SUCCESS ? 0 : -1;
}

int mpp_ge_fillrect(struct mpp_ge *ge, struct ge_fillrect *fillrect)
{
	if (!ge || !ge->vg)
		return -1;

	struct mpp_buf *dst = &fillrect->dst_buf;

	if (fillrect->type == GE_NO_GRADIENT)
		return NORM_ERR(artvg_clear(ge->vg, dst, fillrect->start_color));

	int grad_w = dst->crop_en ? dst->crop.width : dst->size.width;
	int grad_h = dst->crop_en ? dst->crop.height : dst->size.height;

	artvg_gradient_t grad = {0};
	grad.start.x = 0;
	grad.start.y = 0;

	if (fillrect->type == GE_H_LINEAR_GRADIENT) {
		grad.end.x = grad_w;
		grad.end.y = 0;
	} else if (fillrect->type == GE_V_LINEAR_GRADIENT) {
		grad.end.x = 0;
		grad.end.y = grad_h;
	} else {
		return -1;
	}

	grad.colors[0] = fillrect->start_color;
	grad.stops[0] = 0;
	grad.colors[1] = fillrect->end_color;
	grad.stops[1] = 255;
	grad.count = 2;
	grad.precision = ARTVG_GRADIENT_PRECISION_256;
	grad.spread = ARTVG_GRADIENT_SPREAD_NONE;

	artvg_ctrl_t ctrl = {0};
	ge_ctrl_to_artvg_ctrl(&fillrect->ctrl, &ctrl);

	return NORM_ERR(artvg_fill_gradient(ge->vg, dst, &ctrl, &grad));
}

int mpp_ge_bitblt(struct mpp_ge *ge, struct ge_bitblt *blt)
{
	if (!ge || !ge->vg)
		return -1;

	struct mpp_buf *src = &blt->src_buf;
	struct mpp_buf *dst = &blt->dst_buf;
	unsigned int flags = blt->ctrl.flags;

	int src_w = src->crop_en ? src->crop.width : src->size.width;
	int src_h = src->crop_en ? src->crop.height : src->size.height;
	int dst_w = dst->crop_en ? dst->crop.width : dst->size.width;
	int dst_h = dst->crop_en ? dst->crop.height : dst->size.height;

	int rotation   = MPP_ROTATION_GET(flags);
	int flip_h     = MPP_FLIP_H_GET(flags);
	int flip_v     = MPP_FLIP_V_GET(flags);
	int need_xform = (rotation != 0) || flip_h || flip_v;

	int eff_sw = (rotation == 1 || rotation == 3) ? src_h : src_w;
	int eff_sh = (rotation == 1 || rotation == 3) ? src_w : src_h;
	int need_scale = (eff_sw != dst_w) || (eff_sh != dst_h);

	artvg_ctrl_t ctrl = {0};
	ge_ctrl_to_artvg_ctrl(&blt->ctrl, &ctrl);

	if (!need_scale && !need_xform) {
		artvg_blit_ctl_t blit_ctl = {0};
		return NORM_ERR(artvg_blit(ge->vg, src, dst, NULL, &ctrl, &blit_ctl));
	}

	if (!need_scale) {
		artvg_blit_ctl_t blit_ctl = {0};
		ge_flags_to_blit_ctl(flags, &blit_ctl);
		return NORM_ERR(artvg_blit(ge->vg, src, dst, NULL, &ctrl, &blit_ctl));
	}

	float sx = (float)dst_w / eff_sw;
	float sy = (float)dst_h / eff_sh;

	artvg_matrix_t m;
	artvg_matrix_identity(&m);
	artvg_matrix_translate(dst_w / 2.0f, dst_h / 2.0f, &m);
	artvg_matrix_scale(sx, sy, &m);
	artvg_matrix_rotate((float)rotation * 90.0f, &m);
	artvg_matrix_scale(flip_h ? -1.0f : 1.0f, flip_v ? -1.0f : 1.0f, &m);
	artvg_matrix_translate(-src_w / 2.0f, -src_h / 2.0f, &m);

	artvg_transform_edge_t edge = {0};
	return NORM_ERR(artvg_affine(ge->vg, src, dst, NULL, &m, &ctrl, &edge));
}

int mpp_ge_rotate(struct mpp_ge *ge, struct ge_rotation *rot)
{
	if (!ge || !ge->vg)
		return -1;

	float angle_rad = atan2f(rot->angle_sin * S2_12_SCALE, rot->angle_cos * S2_12_SCALE);
	float angle_deg = angle_rad * 180.0f / M_PI;

	float dst_cx = rot->dst_rot_center.x;
	float dst_cy = rot->dst_rot_center.y;
	float src_cx = rot->src_rot_center.x;
	float src_cy = rot->src_rot_center.y;

	if (rot->dst_buf.crop_en) {
		dst_cx -= rot->dst_buf.crop.x;
		dst_cy -= rot->dst_buf.crop.y;
	}
	if (rot->src_buf.crop_en) {
		src_cx -= rot->src_buf.crop.x;
		src_cy -= rot->src_buf.crop.y;
	}

	artvg_matrix_t m;
	artvg_matrix_identity(&m);
	artvg_matrix_translate(dst_cx, dst_cy, &m);
	artvg_matrix_rotate(angle_deg, &m);
	artvg_matrix_translate(-src_cx, -src_cy, &m);

	artvg_ctrl_t ctrl = {0};
	ge_ctrl_to_artvg_ctrl(&rot->ctrl, &ctrl);

	artvg_transform_edge_t edge = {0};
	return NORM_ERR(artvg_affine(ge->vg, &rot->src_buf, &rot->dst_buf, NULL, &m, &ctrl, &edge));
}

int mpp_ge_emit(struct mpp_ge *ge)
{
	if (!ge || !ge->vg)
		return -1;

	return NORM_ERR(artvg_flush(ge->vg));
}

int mpp_ge_sync(struct mpp_ge *ge)
{
	if (!ge || !ge->vg)
		return -1;

	return NORM_ERR(artvg_wait_finish(ge->vg));
}
