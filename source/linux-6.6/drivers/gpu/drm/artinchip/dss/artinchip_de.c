// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#include <linux/component.h>
#include <linux/module.h>
#include <linux/reset.h>
#include <linux/delay.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/of.h>
#include <linux/of_graph.h>
#include <linux/iopoll.h>
#include <linux/string.h>

#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_property.h>
#include <drm/artinchip_drm.h>

#include "artinchip_drm_drv.h"
#include "artinchip_de.h"
#include "artinchip_plane.h"
#include "artinchip_cmdq_helper.h"

#define PLANE_LAYER_SCALE(src, scale) ((u32)(((u64)(src) * (scale) + 32768) >> 16))
#define DE_INT_LINE_WINDOW_US		1500

static void artinchip_atomic_crtc_reset(struct drm_crtc *crtc)
{
	struct artinchip_crtc_state *artinchip_state =
		kzalloc(sizeof(*artinchip_state), GFP_KERNEL);

	if (crtc->state)
		__drm_atomic_helper_crtc_destroy_state(crtc->state);

	__drm_atomic_helper_crtc_reset(crtc, &artinchip_state->base);
}

static struct drm_crtc_state *
artinchip_atomic_crtc_duplicate_state(struct drm_crtc *crtc)
{
	struct artinchip_crtc_state *artinchip_state, *old_state;

	if (WARN_ON(!crtc->state))
		return NULL;

	old_state = to_artinchip_crtc_state(crtc->state);
	artinchip_state = kzalloc(sizeof(*artinchip_state), GFP_KERNEL);
	if (!artinchip_state)
		return NULL;

	__drm_atomic_helper_crtc_duplicate_state(crtc, &artinchip_state->base);

	drm_mode_copy(&artinchip_state->native_mode, &old_state->native_mode);

	memcpy(artinchip_state->layer, old_state->layer, sizeof(artinchip_state->layer));
	artinchip_state->layer_order = old_state->layer_order;
	artinchip_state->active_mask = old_state->active_mask;

	artinchip_state->disp_enhance = old_state->disp_enhance;

	return &artinchip_state->base;
}

static void artinchip_atomic_crtc_destroy_state(struct drm_crtc *crtc,
					   struct drm_crtc_state *state)
{
	struct artinchip_crtc_state *artinchip_state = to_artinchip_crtc_state(state);

	__drm_atomic_helper_crtc_destroy_state(state);
	kfree(artinchip_state);
}

static int de_crtc_enable_vblank(struct drm_crtc *crtc)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	void __iomem *base = dp->de->regs;

	DRM_DEBUG_DRIVER("\n");

	reg_set_bit(base + OUT_TIMING_INT(dp->id), TIMING_INIT_V_BLANK_FLAG);
	reg_set_bit(base + OUT_TIMING_INT(dp->id), TIMING_INIT_UNDERFLOW_FLAG);
	reg_set_bit(base + OUT_TIMING_INT(dp->id), CMDQ_FINISH_FLAG);

	return 0;
}

static void de_crtc_disable_vblank(struct drm_crtc *crtc)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	void __iomem *base = dp->de->regs;

	DRM_DEBUG_DRIVER("\n");

	reg_clr_bit(base + OUT_TIMING_INT(dp->id), TIMING_INIT_V_BLANK_FLAG);
}

static int de_crtc_atomic_set_property(struct drm_crtc *crtc,
				       struct drm_crtc_state *state,
				       struct drm_property *property,
				       u64 val)
{
	struct artinchip_crtc_state *astate = to_artinchip_crtc_state(state);
	struct disp_port *dp = crtc_to_disp_port(crtc);

	if (property == dp->props.hue)
		astate->disp_enhance.hue = (s32)(s64)val;
	else if (property == dp->props.saturation)
		astate->disp_enhance.saturation = (s32)(s64)val;
	else if (property == dp->props.brightness)
		astate->disp_enhance.brightness = (s32)(s64)val;
	else if (property == dp->props.contrast)
		astate->disp_enhance.contrast = (s32)(s64)val;
	else
		return -EINVAL;

	return 0;
}

static int de_crtc_atomic_get_property(struct drm_crtc *crtc,
				       const struct drm_crtc_state *state,
				       struct drm_property *property,
				       u64 *val)
{
	const struct artinchip_crtc_state *astate = to_artinchip_crtc_state(state);
	struct disp_port *dp = crtc_to_disp_port(crtc);
	s32 value;

	if (property == dp->props.hue)
		value = astate->disp_enhance.hue;
	else if (property == dp->props.saturation)
		value = astate->disp_enhance.saturation;
	else if (property == dp->props.brightness)
		value = astate->disp_enhance.brightness;
	else if (property == dp->props.contrast)
		value = astate->disp_enhance.contrast;
	else
		return -EINVAL;

	*val = (u64)(s64)value;

	return 0;
}

static const struct drm_crtc_funcs de_crtc_funcs = {
	.set_config             = drm_atomic_helper_set_config,
	.destroy                = drm_crtc_cleanup,
	.page_flip              = drm_atomic_helper_page_flip,
	.reset                  = artinchip_atomic_crtc_reset,
	.atomic_duplicate_state = artinchip_atomic_crtc_duplicate_state,
	.atomic_destroy_state   = artinchip_atomic_crtc_destroy_state,
	.atomic_set_property    = de_crtc_atomic_set_property,
	.atomic_get_property    = de_crtc_atomic_get_property,
	.enable_vblank          = de_crtc_enable_vblank,
	.disable_vblank         = de_crtc_disable_vblank,
};

static int de_crtc_atomic_check_gamma(struct drm_crtc *crtc,
					struct drm_crtc_state *crtc_state)
{
	u32 len;

	if (!crtc_state->color_mgmt_changed || !crtc_state->gamma_lut)
		return 0;

	len = drm_color_lut_size(crtc_state->gamma_lut);
	if (len != 64 && len != 256) {
		DRM_ERROR("Invalid LUT size, got %d, expected 64 or 256\n", len);
		return -EINVAL;
	}

	return 0;
}

static u32 plane_scale_factor(u32 src, u32 dst)
{
	u64 temp = (u64)src << 16;

	temp += (dst >> 1);

	return (u32)(temp / dst);
}

static int
de_crtc_check_layer(struct drm_crtc_state *crtc_state,
			   unsigned int layer_id,
			   struct artinchip_layer_config *layer)
{
	const struct artinchip_layer_desc *desc = NULL;
	const struct drm_format_info *format = NULL;
	const struct drm_plane_state *pstate;
	struct drm_plane *plane;
	u32 base_factor_h = 0, base_factor_v = 0;
	int left = INT_MAX, top = INT_MAX, right = 0, bottom = 0;
	bool base_set = false;
	bool scale_enable = false;

	/* pass 1: bounding box, per-rect output size, layer-wide factor */
	drm_atomic_crtc_state_for_each_plane_state(plane, pstate, crtc_state) {
		struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);
		u32 rect_id = aplane->rect_id;
		int src_w, src_h, dst_w, dst_h;
		u32 factor_h, factor_v;

		if (aplane->desc->layer_id != layer_id || !pstate->visible)
			continue;

		desc = aplane->desc;
		/* a layer has a single LAYER_FORMAT field for all its rects */
		if (format && format != pstate->fb->format) {
			DRM_DEBUG_ATOMIC("layer%d: rect%d format mismatched\n",
					 layer_id, rect_id);
			return -EINVAL;
		}

		format = pstate->fb->format;
		src_w = (drm_rect_width(&pstate->src) >> 16) & ~(format->hsub - 1);
		src_h = (drm_rect_height(&pstate->src) >> 16) & ~(format->vsub - 1);
		dst_w = drm_rect_width(&pstate->dst);
		dst_h = drm_rect_height(&pstate->dst);

		left   = min(left,   pstate->dst.x1);
		top    = min(top,    pstate->dst.y1);
		right  = max(right,  pstate->dst.x1 + dst_w);
		bottom = max(bottom, pstate->dst.y1 + dst_h);

		/* the scaler is layer-wide: any rect needing scaling turns it on */
		scale_enable |= (format->is_yuv && format->format != DRM_FORMAT_YUV444) ||
				src_w != dst_w || src_h != dst_h;

		factor_h = plane_scale_factor(src_w, dst_w);
		factor_v = plane_scale_factor(src_h, dst_h);

		if (!base_set) {
			base_factor_h = factor_h;
			base_factor_v = factor_v;
			base_set = true;
		} else if (factor_h != base_factor_h || factor_v != base_factor_v) {
			DRM_DEBUG_ATOMIC("layer%d: rect%d scaling ratio mismatched\n",
					 layer_id, rect_id);
			return -EINVAL;
		}
	}

	if (!format)			/* no visible rect on this layer */
		return 0;

	layer->point.x = left;
	layer->point.y = top;
	layer->scale.width  = right - left;
	layer->scale.height = bottom - top;
	layer->size.width  = ALIGN(PLANE_LAYER_SCALE(right - left,  base_factor_h),
				   format->hsub);
	layer->size.height = ALIGN(PLANE_LAYER_SCALE(bottom - top, base_factor_v),
				   format->vsub);

	layer->scale_enable = scale_enable;

	if (scale_enable && layer->size.width > desc->max_scaler_width) {
		DRM_DEBUG_ATOMIC("layer%d: scaler input width %d exceeds %u\n",
				 layer_id, layer->size.width, desc->max_scaler_width);
		return -EINVAL;
	}

	/* pass 2: per-rect source coords, needs the final bounding box */
	drm_atomic_crtc_state_for_each_plane_state(plane, pstate, crtc_state) {
		struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);

		if (aplane->desc->layer_id != layer_id || !pstate->visible)
			continue;

		layer->rect[aplane->rect_id].x =
			PLANE_LAYER_SCALE(pstate->dst.x1 - left,  base_factor_h);
		layer->rect[aplane->rect_id].y =
			PLANE_LAYER_SCALE(pstate->dst.y1 - top, base_factor_v);
	}

	return 0;
}

static u8 de_crtc_collect_active_layers(struct drm_crtc *crtc,
					struct drm_atomic_state *state)
{
	struct drm_device *dev = crtc->dev;
	struct drm_plane *plane;
	u8 active = 0;

	drm_for_each_plane(plane, dev) {
		struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);
		struct drm_plane_state *pstate;

		pstate = drm_atomic_get_new_plane_state(state, plane);
		if (!pstate)
			pstate = plane->state;
		if (!pstate || !pstate->fb || pstate->crtc != crtc ||
		    !pstate->visible)
			continue;

		active |= (u8)BIT(aplane->desc->layer_id);
	}

	return active;
}

/*
 * Active layers go to slots 0..k-1 in ascending layer_id order.  Inactive
 * layers of the port fill the remaining slots, also in ascending order.
 * Slots left over when layer_mask has fewer than four layers are zero.
 */
static u32 de_crtc_build_layer_order(struct disp_port *dp, u8 active)
{
	u32 remaining = dp->layer_mask & ~(u32)active;
	u32 order = 0;
	int layer, slot = 0;

	for (layer = 0; layer < MAX_LAYER_NUM; layer++) {
		if (!(active & BIT(layer)))
			continue;
		order |= (u32)layer << (slot * 4);
		slot++;
	}

	for (layer = 0; layer < MAX_LAYER_NUM && slot < MAX_LAYER_NUM; layer++) {
		if (!(remaining & BIT(layer)))
			continue;
		order |= (u32)layer << (slot * 4);
		slot++;
	}

	return order;
}

static int de_crtc_atomic_check(struct drm_crtc *crtc,
				  struct drm_atomic_state *state)
{
	struct drm_crtc_state *crtc_state = drm_atomic_get_new_crtc_state(state,
									  crtc);
	struct artinchip_crtc_state *astate = to_artinchip_crtc_state(crtc_state);
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct drm_display_mode *panel_mode = NULL;
	struct drm_connector_state *conn_state;
	struct drm_connector *conn;

	int i, ret;

	ret = de_crtc_atomic_check_gamma(crtc, crtc_state);
	if (ret)
		return ret;

	if (dp->mode != DE_PORT_MODE_SPLIT || !crtc_state->mode_changed)
		goto skip_changed;

	for_each_new_connector_in_state(state, conn, conn_state, i) {
		if (conn_state->crtc != crtc)
			continue;

		list_for_each_entry(panel_mode, &conn->modes, head) {
			if (panel_mode->type & DRM_MODE_TYPE_PREFERRED)
				break;
		}

		if (!panel_mode)
			panel_mode = list_first_entry(&conn->modes, struct drm_display_mode, head);

		break;
	}

	drm_mode_copy(&astate->native_mode, panel_mode);

	u16 panel_hdisplay = panel_mode->hdisplay;
	u16 hblank = panel_mode->htotal - panel_hdisplay;
	u16 hdisplay = panel_hdisplay * 2;

	crtc_state->mode.hdisplay = hdisplay;
	crtc_state->mode.hsync_start = hdisplay +
		(panel_mode->hsync_start - panel_hdisplay);
	crtc_state->mode.hsync_end = hdisplay +
		(panel_mode->hsync_end - panel_hdisplay);
	crtc_state->mode.htotal = hdisplay + hblank;

	drm_mode_copy(&crtc_state->adjusted_mode, &crtc_state->mode);

skip_changed:
	ret = drm_atomic_add_affected_planes(crtc_state->state, crtc);
	if (ret < 0)
		return ret;

	astate->active_mask = de_crtc_collect_active_layers(crtc, state);
	if (astate->active_mask)
		astate->layer_order = de_crtc_build_layer_order(dp, astate->active_mask);

	for (i = 0; i < MAX_LAYER_NUM; i++) {
		if (!(dp->layer_mask & BIT(i)))
			continue;

		ret = de_crtc_check_layer(crtc_state, i, &astate->layer[i]);
		if (ret)
			return ret;
	}

	DRM_DEBUG_ATOMIC("\n");
	return 0;
}

static void de_crtc_atomic_begin(struct drm_crtc *crtc,
				   struct drm_atomic_state *state)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct cmdq_data *cmdq = dp->cmdq;
	struct drm_device *dev = crtc->dev;
	unsigned long flags;

	if (!cmdq->client)
		cmdq_client_create(cmdq);

	dp->commit_finish = false;

	if (crtc->state->event) {
		WARN_ON(drm_crtc_vblank_get(crtc) != 0);

		spin_lock_irqsave(&dev->event_lock, flags);
		dp->vblank_event = crtc->state->event;
		crtc->state->event = NULL;
		spin_unlock_irqrestore(&dev->event_lock, flags);
	}

	DRM_DEBUG_ATOMIC("\n");
}

static void de_crtc_post_ctrl(struct disp_port *dp,
			      struct drm_crtc_state *crtc_state,
			      bool ccm_enable)
{
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;
	u32 value;

	cmdq_client = cmdq_request_client(cmdq);
	if (!cmdq_client)
		return;

	node = cmdq_get_freelist(cmdq);
	if (!node)
		return;

	value = dp_read(dp, POST_CTRL(dp->id));
	value &= ~(POST_CSC_COLOR_SPACE_MASK | POST_CSC_EN(1) |
		   POST_CCM_EN(1) | POST_GAMMA_EN(1));

	if (dp->output_csc_en)
		value |= POST_CSC_EN(1) | POST_CSC_COLOR_SPACE(dp->output_csc);

	if (crtc_state->gamma_lut)
		value |= POST_GAMMA_EN(1);

	if (ccm_enable)
		value |= POST_CCM_EN(1);

	node->reg_base = POST_CTRL(dp->id) + DE_BASE_ADDRESS;
	node->len = 0;
	node->data[node->len++] = value;
	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void de_crtc_gamma_lut_config(struct disp_port *dp,
				     struct drm_crtc_state *crtc_state)
{
	struct drm_color_lut *lut = crtc_state->gamma_lut->data;
	u32 length = drm_color_lut_size(crtc_state->gamma_lut);
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;
	int i, step;

	DRM_DEBUG_ATOMIC("\n");

	cmdq_client = cmdq_request_client(cmdq);
	if (!cmdq_client)
		return;

	node = cmdq_get_freelist(cmdq);
	if (!node)
		return;

	node->reg_base = GAMMA_RED_LUT(dp->id, 0) + DE_BASE_ADDRESS;
	node->len = 0;

	step = (length == 64) ? 4 : 16;

	for (i = 0; i < 16; i++, lut += step) {
		node->data[i + 0] = ((lut + 0)->red << 0)  | ((lut + 1)->red << 8) |
				    ((lut + 2)->red << 16) | ((lut + 3)->red << 24);
		node->data[i + 16] = ((lut + 0)->green << 0)  | ((lut + 1)->green << 8) |
				     ((lut + 2)->green << 16) | ((lut + 3)->green << 24);
		node->data[i + 32] = ((lut + 0)->blue << 0)  | ((lut + 1)->blue << 8) |
				     ((lut + 2)->blue << 16) | ((lut + 3)->blue << 24);
	}

	node->len = 16 * 3;
	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void de_crtc_ccm_lut_config(struct disp_port *dp, const u32 *matrix)
{
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;
	int i;

	DRM_DEBUG_ATOMIC("\n");

	cmdq_client = cmdq_request_client(cmdq);
	if (!cmdq_client)
		return;

	node = cmdq_get_freelist(cmdq);
	if (!node)
		return;

	node->reg_base = CCM_C00(dp->id) + DE_BASE_ADDRESS;
	node->len = 0;

	for (i = 0; i < CCM_COEF_NUM; i++)
		node->data[node->len++] = matrix[i];

	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void de_crtc_ctm_config(struct disp_port *dp,
			       struct drm_crtc_state *crtc_state)
{
	struct drm_color_ctm *ctm = crtc_state->ctm->data;
	u32 matrix[CCM_COEF_NUM];
	int i;

	for (i = 0; i < CCM_COEF_NUM; i++)
		matrix[i] = lower_32_bits(ctm->matrix[i]);

	de_crtc_ccm_lut_config(dp, matrix);
}

static bool
de_crtc_disp_enhance_changed(struct drm_crtc *crtc,
			     struct drm_atomic_state *state,
			     const struct artinchip_disp_enhance *enhance)
{
	struct drm_crtc_state *old_state = drm_atomic_get_old_crtc_state(state,
									crtc);
	const struct artinchip_disp_enhance *old;

	if (!old_state)
		return true;

	old = &to_artinchip_crtc_state(old_state)->disp_enhance;

	return enhance->hue != old->hue ||
	       enhance->saturation != old->saturation ||
	       enhance->brightness != old->brightness ||
	       enhance->contrast != old->contrast;
}

static void de_crtc_color_mgmt_config(struct disp_port *dp,
				      struct drm_crtc *crtc,
				      struct drm_atomic_state *state)
{
	struct drm_crtc_state *crtc_state = crtc->state;
	struct artinchip_crtc_state *astate = to_artinchip_crtc_state(crtc_state);
	bool modeset = drm_atomic_crtc_needs_modeset(crtc_state);
	bool reload = crtc_state->color_mgmt_changed || modeset;
	bool neutral = artinchip_disp_enhance_is_neutral(&astate->disp_enhance);
	bool ccm_enable = crtc_state->ctm || !neutral;
	bool enhance_dirty = de_crtc_disp_enhance_changed(crtc, state,
							  &astate->disp_enhance);
	u32 ccm[CCM_COEF_NUM];

	if (!crtc_state->color_mgmt_changed && !enhance_dirty && !modeset)
		return;

	if (reload && crtc_state->gamma_lut)
		de_crtc_gamma_lut_config(dp, crtc_state);

	if (crtc_state->ctm) {
		if (reload)
			de_crtc_ctm_config(dp, crtc_state);
		if (enhance_dirty)
			DRM_DEBUG_ATOMIC("CTM takes priority over disp_enhance\n");
	} else if (!neutral && (enhance_dirty || modeset)) {
		artinchip_disp_enhance_matrix(&astate->disp_enhance, ccm);
		de_crtc_ccm_lut_config(dp, ccm);
	}

	de_crtc_post_ctrl(dp, crtc_state, ccm_enable);
}

static void de_crtc_cmdq_start(struct disp_port *dp, struct cmdq_client *client)
{
	if (!list_empty(&client->runqueue)) {
		reg_write(dp->de->regs + CMDQ_HEADER_LOW_ADDR(dp->id),
				client->head->dma_addr);
		reg_write(dp->de->regs + CMDQ_CONFIG(dp->id),
				CMDQ_HEAD_LEN(client->len) | CQ_RDY(1));
	}
}

static void de_crtc_atomic_flush(struct drm_crtc *crtc,
				  struct drm_atomic_state *state)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct drm_pending_vblank_event *event = crtc->state->event;
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *client = cmdq_request_client(cmdq);

	DRM_DEBUG_ATOMIC("DE PORT %d Atomic Flush\n", dp->id);

	de_crtc_color_mgmt_config(dp, crtc, state);

	de_crtc_cmdq_start(dp, client);

	if (event) {
		crtc->state->event = NULL;

		spin_lock_irq(&crtc->dev->event_lock);
		if (drm_crtc_vblank_get(crtc) == 0)
			drm_crtc_arm_vblank_event(crtc, event);
		else
			drm_crtc_send_vblank_event(crtc, event);

		spin_unlock_irq(&crtc->dev->event_lock);
	}
}

void artinchip_crtc_timing_enable(struct disp_port *dp, u32 enable)
{
	struct artinchip_de *de = disp_port_to_de(dp);

	DRM_DEBUG_DRIVER("DE PORT %d, mode: %d, Timing %s\n",
			 dp->id, dp->mode, enable ? "Enable" : "Disable");

	if (enable) {
		if (dp->mode) {
			reg_set_bits(de->regs + DE_CTRL,
				     DE_DISPLAY_MODE_MASK,
				     DE_DISPLAY_MODE(dp->mode));
			reg_set_bit(de->regs + DE_CTRL, DE_PORT_TIMING_EN);
		} else {
			u32 val = TIMING_EN;

			if (dp->crtc.state &&
			    (dp->crtc.state->adjusted_mode.flags &
			     DRM_MODE_FLAG_INTERLACE))
				val |= TIMING_FILED_MODE(1);
			reg_set_bits(de->regs + OUT_TIMING_CTRL(dp->id),
				     TIMING_EN | TIMING_FILED_MODE(1), val);
		}
	} else {
		reg_clr_bit(de->regs + OUT_TIMING_CTRL(dp->id), TIMING_EN);
		reg_clr_bit(de->regs + DE_CTRL, DE_PORT_TIMING_EN);
	}
}

static u16 artinchip_de_calc_int_line(struct drm_display_mode *mode)
{
	u16 vtotal = mode->vtotal;
	u16 int_line;
	u64 lines;

	lines = (u64)DE_INT_LINE_WINDOW_US * mode->clock;
	lines = div_u64(lines, (u64)mode->htotal * 1000);
	lines = clamp_t(u64, lines, 1, vtotal - 1);

	int_line = vtotal - lines;

	if (mode->flags & DRM_MODE_FLAG_INTERLACE)
		int_line /= 2;

	return int_line;
}

static void artinchip_crtc_timing_config(struct disp_port *dp, u32 id,
						struct drm_display_mode *mode)
{
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;

	u16 hdisplay = mode->hdisplay;
	u16 hbp = mode->htotal - mode->hsync_end;
	u16 hfp = mode->hsync_start - mode->hdisplay;
	u16 hsync = mode->hsync_end - mode->hsync_start;

	u16 vdisplay = mode->vdisplay;
	u16 vbp = mode->vtotal - mode->vsync_end;
	u16 vfp = mode->vsync_start - mode->vdisplay;
	u16 vsync = mode->vsync_end - mode->vsync_start;
	u16 int_line;

	bool h_pol = !!(mode->flags & DRM_MODE_FLAG_PHSYNC);
	bool v_pol = !!(mode->flags & DRM_MODE_FLAG_PVSYNC);

	cmdq_client = cmdq_request_client(cmdq);

	node = cmdq_get_freelist(cmdq);
	node->reg_base = OUT_TIMING_INT(id) + DE_BASE_ADDRESS;
	node->len = 0;

	if (dp->mode == DE_PORT_MODE_BONDED || dp->mode == DE_PORT_MODE_SPLIT)
		hdisplay /= 2;

	int_line = artinchip_de_calc_int_line(mode);

	/* Skip OUT_TIMING_CTRL, Timing enable in the end */
	node->data[node->len++] = CMDQ_ERROR_INT	| CMDQ_FINISH_INT |
				  TIMING_INIT_UNDERFLOW | TIMING_INIT_V_BLANK | TIMING_INIT_LINE;
	node->data[node->len++] = 0x0; /* Timing Interrupt Status Register */
	node->data[node->len++] = TIMING_LINE_SET_PREFETCH_LINE(0x2) |
				  TIMING_LINE_SET_INT_LINE(int_line);
	node->data[node->len++] = TIMING_ACTIVE_SIZE_SET(hdisplay, vdisplay);
	node->data[node->len++] = TIMING_H_PORCH_SET(hfp, hbp);
	node->data[node->len++] = TIMING_V_PORCH_SET(vfp, vbp);
	node->data[node->len++] = TIMING_SYNC_PLUSE_SET_H_V(hsync, vsync);
	node->data[node->len++] = TIMING_POL_SET_H_V(h_pol, v_pol);

	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void artinchip_crtc_composer_config(struct disp_port *dp, u32 id,
						struct drm_display_mode *mode)
{
	struct artinchip_crtc_state *cstate;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;
	struct cmdq_data *cmdq = dp->cmdq;
	unsigned int index = id;

	u16 hdisplay = mode->hdisplay;
	u16 vdisplay = mode->vdisplay;

	cmdq_client = cmdq_request_client(cmdq);
	cstate = to_artinchip_crtc_state(dp->crtc.state);

	node = cmdq_get_freelist(cmdq);
	node->reg_base = COMP_CTRL(index) + DE_BASE_ADDRESS;
	node->len = 0;

	node->data[node->len++] = COMP_DE_P_MUL(0) | COMP_BG_BLEND_EN(0);
	node->data[node->len++] = cstate->layer_order;
	node->data[node->len++] = COMP_BG_COLOR_SET(0x00, 0x00, 0x00);
	node->data[node->len++] = COMP_OUTPUT_SIZE_SET(hdisplay, vdisplay);

	node->data[node->len++] = COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1);
	node->data[node->len++] = COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1);
	node->data[node->len++] = COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1);

	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void __maybe_unused artinchip_crtc_debug_enable(struct disp_port *dp)
{
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;

	cmdq_client = cmdq_request_client(cmdq);

	node = cmdq_get_freelist(cmdq);
	node->reg_base = COLOR_BAR_CTRL(dp->id) + DE_BASE_ADDRESS;
	node->len = 0;

	node->data[node->len++] = COLOR_DEBUG_MODE(0x1);
	node->enable = 1;
	cmdq_add_node(cmdq_client, node);
}

static void artinchip_crtc_top_config(struct disp_port *dp)
{
	struct artinchip_de *de = disp_port_to_de(dp);

	reg_write(de->regs + POTR_LAYER_SEL(dp->id), dp->layer_mask);

	reg_write(de->regs + DE_TOP_OUTSTANDING,
		  QOS_WQ_THR0(1) | QOS_WQ_THR1(4) |
		  QOS_RQ_THR0(1) | QOS_RQ_THR1(4));
}

static void artinchip_crtc_output_csc_config(struct disp_port *dp)
{
	u32 value;

	if (!dp->output_csc_en)
		return;

	value = dp_read(dp, POST_CTRL(dp->id));
	value &= ~POST_CSC_COLOR_SPACE_MASK;
	value |= POST_CSC_EN(1) | POST_CSC_COLOR_SPACE(dp->output_csc);
	dp_write(dp, POST_CTRL(dp->id), value);
}

static void artinchip_crtc_top_enable(struct artinchip_de *de)
{
	int ret;
	u32 val;

	if (reg_read(de->regs + DE_CTRL) & DE_CTRL_EN)
		return;

	reg_set_bit(de->regs + DE_CTRL, DE_CTRL_EN);

	ret = readl_poll_timeout(de->regs + TOP_INT_STATUS,
		val, val & DE_INIT_DONE_STATUS,
		1000, DE_TIMEOUT_US);
	if (ret) {
		pr_err("Timeout during wait DE Init done state\n");
		return;
	}

	reg_write(de->regs + TOP_INT_STATUS, val);
	reg_write(de->regs + CQ_PRIORITY, 0x10);
}

int artinchip_crtc_splash_handover(struct drm_crtc *crtc,
				   struct drm_display_mode *mode)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct artinchip_de *de = disp_port_to_de(dp);
	int i;

	if (!de->prepared) {
		reset_control_deassert(de->reset);
		clk_prepare_enable(de->mclk);

		de->prepared = true;
		artinchip_crtc_top_enable(de);
	}

	artinchip_crtc_top_config(dp);
	artinchip_crtc_output_csc_config(dp);

	dp->timing_en = true;
	drm_crtc_vblank_on(crtc);

	if (dp->mode != DE_PORT_MODE_SINGLE) {
		for (i = 0; i < 2; i++)
			artinchip_crtc_timing_config(dp, i, mode);
	} else {
		artinchip_crtc_timing_config(dp, dp->id, mode);
	}

	return 0;
}

static void de_crtc_atomic_enable(struct drm_crtc *crtc,
				    struct drm_atomic_state *state)
{
	struct drm_display_mode *adjusted_mode = &crtc->state->adjusted_mode;
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct artinchip_de *de = disp_port_to_de(dp);
	int i;

	if (!de->prepared) {
		clk_set_rate(de->mclk, de->mclk_rate);
		reset_control_deassert(de->reset);
		clk_prepare_enable(de->mclk);
		de->prepared = true;

		artinchip_crtc_top_enable(de);
	}

	artinchip_crtc_top_config(dp);
	artinchip_crtc_output_csc_config(dp);

	if (dp->mode != DE_PORT_MODE_SINGLE) {
		for (i = 0; i < 2; i++) {
			artinchip_crtc_composer_config(dp, i, adjusted_mode);
			artinchip_crtc_timing_config(dp, i, adjusted_mode);
		}
	} else {
		artinchip_crtc_composer_config(dp, dp->id, adjusted_mode);
		artinchip_crtc_timing_config(dp, dp->id, adjusted_mode);
	}

	drm_crtc_vblank_on(crtc);

	// FIXME just enable color bar debug mode
	// artinchip_crtc_debug_enable(dp);
}

static bool de_any_crtc_active(struct artinchip_de *de,
			       struct drm_atomic_state *state)
{
	struct drm_crtc_state *crtc_state;
	unsigned int i;

	for (i = 0; i < de->ports_count; i++) {
		crtc_state = drm_atomic_get_new_crtc_state(state,
							   &de->ports[i].crtc);
		/* crtc not in this commit, use its current state */
		if (crtc_state ? crtc_state->active
			       : de->ports[i].crtc.state->active)
			return true;
	}

	return false;
}
static void artinchip_de_handle_line(struct disp_port *dp)
{
	struct artinchip_pending_line_event *e;
	struct drm_artinchip_line_event *le;
	struct timespec64 now;
	unsigned long flags;

	spin_lock_irqsave(&dp->crtc.dev->event_lock, flags);
	e = dp->line_event;
	dp->line_event = NULL;
	spin_unlock_irqrestore(&dp->crtc.dev->event_lock, flags);

	if (!e)
		return;

	le = &e->event;

	le->sequence = drm_crtc_vblank_count(&dp->crtc);
	le->crtc_id  = dp->crtc.base.id;
	ktime_get_ts64(&now);
	le->tv_sec   = now.tv_sec;
	le->tv_usec  = now.tv_nsec / NSEC_PER_USEC;

	drm_send_event(dp->de->drm, &e->base);
}

static void de_crtc_atomic_disable(struct drm_crtc *crtc,
				     struct drm_atomic_state *state)
{
	struct disp_port *dp = crtc_to_disp_port(crtc);
	struct artinchip_de *de = disp_port_to_de(dp);
	struct artinchip_drm_plane *plane;

	DRM_DEBUG_ATOMIC("DE disp port %d Disable\n", dp->id);

	dp->timing_en = false;

	/*
	 * Disable all planes on this CRTC. Do not use
	 * drm_atomic_helper_disable_planes_on_crtc() here: it would queue
	 * commands into a CMDQ client that is never started, because
	 * atomic_flush() is skipped for an inactive CRTC, and the DE clock
	 * may be turned off below.
	 */
	list_for_each_entry(plane, &dp->plane_list, list)
		plane->enable = false;

	drm_crtc_vblank_off(crtc);

	if (de->prepared && !de_any_crtc_active(de, state)) {
		clk_disable_unprepare(de->mclk);
		reset_control_assert(de->reset);
		de->prepared = false;
	}

	if (crtc->state->event) {
		spin_lock_irq(&crtc->dev->event_lock);
		drm_crtc_send_vblank_event(crtc, crtc->state->event);
		spin_unlock_irq(&crtc->dev->event_lock);

		crtc->state->event = NULL;
	}

	if (dp->line_event)
		artinchip_de_handle_line(dp);
}

static const struct drm_crtc_helper_funcs de_crtc_helper_funcs = {
	.atomic_check   = de_crtc_atomic_check,
	.atomic_begin   = de_crtc_atomic_begin,
	.atomic_enable  = de_crtc_atomic_enable,
	.atomic_disable = de_crtc_atomic_disable,
	.atomic_flush   = de_crtc_atomic_flush,
};

static irqreturn_t artinchip_de_top_interrupt(int irq, void *data)
{
	struct artinchip_de *de = data;
	unsigned int status;

	status = reg_read(de->regs + TOP_INT_STATUS);
	reg_write(de->regs + TOP_INT_STATUS, status);

	return IRQ_HANDLED;
}

static void artinchip_de_finish_page_flip(struct disp_port *dp,
							struct drm_device *dev)
{
	unsigned long flags;

	spin_lock_irqsave(&dev->event_lock, flags);
	if (dp->vblank_event) {
		drm_crtc_send_vblank_event(&dp->crtc, dp->vblank_event);
		drm_crtc_vblank_put(&dp->crtc);
		dp->vblank_event = NULL;
	}
	spin_unlock_irqrestore(&dev->event_lock, flags);
}

static irqreturn_t artinchip_de_port_interrupt(int irq, void *data)
{
	struct disp_port *dp = data;
	struct artinchip_de *de = dp->de;
	struct drm_crtc *crtc = &dp->crtc;
	unsigned int status;

	status = reg_read(de->regs + OUT_TIMING_INT_STATUS(dp->id));
	reg_write(de->regs + OUT_TIMING_INT_STATUS(dp->id), status);

	if (status & CMDQ_FINISH_FLAG) {
		dp->commit_finish = true;
		wake_up(&dp->commit);
		artinchip_de_finish_page_flip(dp, crtc->dev);
	}

	if (status & TIMING_INIT_V_BLANK_FLAG)
		drm_crtc_handle_vblank(crtc);

	if (status & TIMING_INIT_LINE_FLAG)
		artinchip_de_handle_line(dp);

	if (status & TIMING_INIT_UNDERFLOW_FLAG) {
		dp->uf_cnt++;
		if (dp->uf_cnt == 1 || (dp->uf_cnt % 1000 == 0))
		DRM_ERROR("DE port %u underflow error (irq status: %#x), cnt %d\n",
			  dp->id, status, dp->uf_cnt);
	}

	return IRQ_HANDLED;
}

static const struct of_device_id artinchip_de_dt_ids[] = {
	{
		.compatible = "artinchip,aic-de-v2.0",
	},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_de_dt_ids);

static struct artinchip_drm_plane *
artinchip_crtc_find_primary_plane(struct disp_port *dp)
{
	struct artinchip_drm_plane *artinchip_plane;

	list_for_each_entry(artinchip_plane, &dp->plane_list, list)
		if (artinchip_plane->base.type == DRM_PLANE_TYPE_PRIMARY)
			return artinchip_plane;

	return NULL;
}

static int de_crtc_disp_enhance_create_properties(struct drm_device *drm_dev,
						  struct disp_port *dp)
{
	struct {
		const char *name;
		s64 min;
		s64 max;
		struct drm_property **prop;
	} prop_table[] = {
		{ "hue", DISP_ENHANCE_HUE_MIN,
		  DISP_ENHANCE_HUE_MAX, &dp->props.hue },
		{ "saturation", DISP_ENHANCE_SAT_MIN,
		  DISP_ENHANCE_SAT_MAX, &dp->props.saturation },
		{ "brightness", DISP_ENHANCE_BRI_MIN,
		  DISP_ENHANCE_BRI_MAX, &dp->props.brightness },
		{ "contrast", DISP_ENHANCE_CON_MIN,
		  DISP_ENHANCE_CON_MAX, &dp->props.contrast },
	};
	struct drm_property *prop;
	int i;

	for (i = 0; i < ARRAY_SIZE(prop_table); i++) {
		prop = drm_property_create_signed_range(
			drm_dev, 0, prop_table[i].name,
			prop_table[i].min, prop_table[i].max);
		if (!prop)
			return -ENOMEM;

		*prop_table[i].prop = prop;
		drm_object_attach_property(&dp->crtc.base, prop, 0);
	}

	return 0;
}

static int
artinchip_drm_crtcs_create(struct drm_device *drm_dev, struct artinchip_de *de)
{
	struct artinchip_drm_plane *artinchip_plane;
	struct drm_crtc *crtc;
	struct disp_port *dp;
	int i, ret;

	for (i = 0; i < MAX_PORT_NUM; i++) {
		dp = &de->ports[i];
		crtc = &dp->crtc;

		if (!is_dp_needs_crtc(dp))
			continue;

		ret = artinchip_de_port_layers_init(drm_dev, de, i);
		if (ret)
			return ret;

		artinchip_plane = artinchip_crtc_find_primary_plane(dp);
		if (!artinchip_plane) {
			DRM_ERROR("Failed to find port %d primary plane\n", dp->id);
			return -EINVAL;
		}

		ret = drm_crtc_init_with_planes(drm_dev, crtc,
						&artinchip_plane->base,
						NULL, &de_crtc_funcs,
						dp->id == 0 ? "PORT0" : "PORT1");
		if (ret) {
			DRM_ERROR("Failed to init CRTC with primary plane\n");
			return ret;
		}

		drm_crtc_helper_add(crtc, &de_crtc_helper_funcs);
		crtc->port = dp->node;
		init_waitqueue_head(&dp->commit);

		ret = de_crtc_disp_enhance_create_properties(drm_dev, dp);
		if (ret) {
			DRM_ERROR("Failed to create disp enhance properties\n");
			return ret;
		}

		/* Keep the gamma size at 256 to avoid compatibility issues */
		ret = drm_mode_crtc_set_gamma_size(crtc, 256);
		if (ret) {
			DRM_ERROR("Failed to set gamma size\n");
			return ret;
		}

		drm_crtc_enable_color_mgmt(crtc, 0, true, 256);

	}

	return 0;
}

static int artinchip_check_de_ports(struct artinchip_de *de)
{
	int i;

	if (de->ports_count == 1) {
		DRM_DEBUG_DRIVER("display engine only one port\n");
		return 0;
	}

	for (i = 0; i < de->ports_count; i++) {
		if (de->ports[i].mode != DE_PORT_MODE_SINGLE)
			return 0;
	}

	if (de->ports_count == 0) {
		DRM_ERROR("no valid disp port\n");
		return -EINVAL;
	}

	if (de->ports[0].primary_layer == de->ports[1].primary_layer) {
		DRM_ERROR("disp ports have same primary layer\n");
		return -EINVAL;
	}

	if (de->ports[0].layer_mask & de->ports[1].layer_mask) {
		DRM_ERROR("disp ports have same layer id\n");
		return -EINVAL;
	}

	return 0;
}

static int de_port_parse_property(struct device *dev,
			struct disp_port *dp, struct device_node *node)
{
	struct device_node *ep, *remote_ep, *remote;
	int ret = 0;

	ret |= of_property_read_u32(node, "aic,layer-mask", &dp->layer_mask);
	ret |= of_property_read_u32(node, "aic,primary-layer", &dp->primary_layer);
	if (ret) {
		dev_err(dev, "Failed to parse disp port%d property\n", dp->id);
		return ret;
	}
	dp->node = node;

	if (!(dp->layer_mask & BIT(dp->primary_layer))) {
		dev_err(dev, "primary layer (%d) and layer mask (%#x) mismatch\n",
			dp->primary_layer, dp->layer_mask);
		return -EINVAL;
	}

	if (of_property_read_u32(node, "aic,dp-mode", &dp->mode))
		dp->mode = DE_PORT_MODE_SINGLE;

	ep = NULL;
	for_each_child_of_node(node, ep) {
		if (of_node_name_eq(ep, "endpoint"))
			break;
	}
	if (!ep)
		return 0;

	remote_ep = of_graph_get_remote_endpoint(ep);
	of_node_put(ep);
	if (!remote_ep)
		return 0;

	remote = of_graph_get_port_parent(remote_ep);
	of_node_put(remote_ep);
	if (!remote)
		return 0;

	if (!of_property_read_u32(remote, "csc-color-space", &dp->output_csc)) {
		if (dp->output_csc > DE_CSC_BT709_FULL) {
			dev_err(dev, "invalid csc-color-space %u on %pOF\n",
				dp->output_csc, remote);
			of_node_put(remote);
			return -EINVAL;
		}
		dp->output_csc_en = true;
	}
	of_node_put(remote);

	return 0;
}

static int artinchip_de_ports_parse(struct device *dev, struct artinchip_de *de)
{
	struct device_node *ep, *ports;
	unsigned int id, count = 0;
	struct cmdq_data *cmdq;
	struct disp_port *dp;

	ports = of_get_child_by_name(dev->of_node, "ports");
	if (!ports) {
		DRM_DEV_ERROR(dev, "Failed to get ports node\n");
		return -EINVAL;
	}

	for_each_child_of_node(ports, ep) {
		if (!of_device_is_available(ep))
			continue;

		if (of_property_read_u32(ep, "reg", &id)) {
			of_node_put(ep);
			of_node_put(ports);
			return -EINVAL;
		}

		dp = &de->ports[count];
		dp->de = de;
		dp->id = id;
		dp->enable = true;

		INIT_LIST_HEAD(&dp->plane_list);

		if (de_port_parse_property(dev, dp, ep)) {
			of_node_put(ep);
			of_node_put(ports);
			return -EINVAL;
		}

		if (cmdq_init_cmdqlist(dev, &cmdq)) {
			dev_err(dev, "Can't init cmdqlist\n");
			of_node_put(ep);
			of_node_put(ports);
			return -EINVAL;
		}

		dp->cmdq = cmdq;
		count++;
	}

	de->ports_count = count;
	of_node_put(ports);

	return artinchip_check_de_ports(de);
}

static int artinchip_de_request_irq(struct artinchip_de *de, struct device *dev)
{
	struct disp_port *dp;
	int i, ret;
	int irq;

	/* Request Top irq */
	irq = platform_get_irq(to_platform_device(dev), 0);
	if (irq < 0) {
		dev_err(dev, "Couldn't get Top interrupt\n");
		return irq;
	}
	de->irq = irq;

	ret = devm_request_irq(dev, irq, artinchip_de_top_interrupt, 0,
			       dev_name(dev), de);
	if (ret) {
		dev_err(dev, "Couldn't request the Top IRQ\n");
		return ret;
	}

	for (i = 0; i < MAX_PORT_NUM; i++) {
		dp = &de->ports[i];

		if (!is_dp_needs_crtc(dp))
			continue;

		irq = platform_get_irq(to_platform_device(dev), dp->id + 1);
		if (irq < 0) {
			dev_err(dev, "Couldn't get disp port %d interrupt\n", dp->id);
			return irq;
		}

		ret = devm_request_irq(dev, irq, artinchip_de_port_interrupt, 0,
							dev_name(dev), dp);
		if (ret) {
			dev_err(dev, "Couldn't request the Port %d IRQ\n", dp->id);
			return ret;
		}
	}

	return 0;
}

static int artinchip_de_bind(struct device *dev, struct device *master,
			      void *data)
{
	struct artinchip_de *de = dev_get_drvdata(dev);
	struct drm_device *drm = data;
	int ret;

	de->drm = drm;

	ret = artinchip_de_ports_parse(dev, de);
	if (ret) {
		dev_err(dev, "Can't parse display ports\n");
		return -EINVAL;
	}

	ret = artinchip_drm_crtcs_create(drm, de);
	if (ret) {
		dev_err(dev, "Can't create drm crtc\n");
		return -EINVAL;
	}

	ret = artinchip_de_request_irq(de, dev);
	if (ret)
		return ret;

	DRM_DEBUG_DRIVER("ArtInChip Display Engine has been bound\n");
	return 0;
}

static void artinchip_de_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_de *de = dev_get_drvdata(dev);
	int i;

	DRM_ERROR("ArtInChip DE unbind\n");

	for (i = 0; i < de->ports_count; i++)
		cmdq_fini_cmdqlist(dev, de->ports[i].cmdq);
}

static const struct component_ops artinchip_de_component_ops = {
	.bind = artinchip_de_bind,
	.unbind = artinchip_de_unbind,
};

static int artinchip_de_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_de *de;
	struct resource *res;
	int ret = 0;

	de = devm_kzalloc(&pdev->dev, sizeof(*de), GFP_KERNEL);
	if (!de)
		return -ENOMEM;

	dev_set_drvdata(dev, de);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res) {
		dev_err(&pdev->dev, "Failed to get resource\n");
		return -ENOMEM;
	}

	de->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(de->regs))
		return PTR_ERR(de->regs);

	de->mclk = devm_clk_get(dev, "de0");
	if (IS_ERR(de->mclk)) {
		dev_err(dev, "Couldn't get de0 clock\n");
		return PTR_ERR(de->mclk);
	}

	de->reset = devm_reset_control_get(dev, "de0");
	if (IS_ERR(de->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(de->reset);
	}

	ret = of_property_read_u32(dev->of_node, "mclk", (u32 *)&de->mclk_rate);
	if (ret) {
		dev_err(dev, "Can't parse CLK_DE rate\n");
		return ret;
	}

	ret = component_add(&pdev->dev, &artinchip_de_component_ops);
	if (ret < 0) {
		dev_err(dev, "Failed to add de component\n");
		return ret;
	}

	DRM_DEBUG_DRIVER("ArtInChip DE has been probed\n");
	return 0;
}

static int artinchip_de_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &artinchip_de_component_ops);
	return 0;
}

struct platform_driver artinchip_de_driver = {
	.probe = artinchip_de_probe,
	.remove = artinchip_de_remove,
	.driver = {
		   .name = "artinchip-de",
		   .of_match_table = of_match_ptr(artinchip_de_dt_ids),
	},
};
