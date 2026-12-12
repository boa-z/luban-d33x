// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_plane_helper.h>
#include <drm/drm_fb_dma_helper.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_blend.h>
#include <drm/artinchip_drm.h>

#include <video/mpp_types.h>

#include "artinchip_drm_drv.h"
#include "artinchip_de.h"
#include "artinchip_plane.h"
#include "artinchip_cmdq_helper.h"

#define DRM_ARTINCHIP_PLANE_CAP_ALPHA	(0x1 << 0)
#define DRM_ARTINCHIP_PLANE_CAP_RECT	(0x1 << 1)
#define DRM_ARTINCHIP_PLANE_CAP_CK	(0x1 << 2)
#define DRM_ARTINCHIP_PLANE_CAP_ZPOS	(0x1 << 3)

#define SCALER_RATIO_2X			(2 << 16)	/* 2x scale ratio in 16.16 fixed point */

enum de_qos_cfg_type {
	DE_QOS_CFG_YUV,
	DE_QOS_CFG_RGB,
};

struct de_qos_cfg {
	u32 wm_low;		/* low watermark */
	u32 wm_high;		/* high watermark */
	u8 qos[3][3];		/* [plane][region 0/1/2] QoS */
	u8 outstanding[3];	/* outstanding of plane 0/1/2 */
};

static const struct de_qos_cfg de_qos_cfgs[] = {
	[DE_QOS_CFG_YUV] = {
		.wm_low = 32, .wm_high = 64,
		.qos = {
			{ 0x6, 0xA, 0xE },	/* plane 0 */
			{ 0x6, 0xA, 0xE },	/* plane 1 */
			{ 0x6, 0xA, 0xE },	/* plane 2 */
		},
		.outstanding = { 0x7, 0x7, 0x7 },
	},
	[DE_QOS_CFG_RGB] = {
		.wm_low = 32 * 3, .wm_high = 64 * 3,
		.qos = {
			{ 0x6, 0xA, 0xE },	/* plane 0 */
			{ 0x6, 0xA, 0xE },	/* plane 1 */
			{ 0x6, 0xA, 0xE },	/* plane 2 */
		},
		.outstanding = { 0xF, 0x0, 0x0 },
	},
};

enum scaler_method {
	SCALER_METHOD_6X4_TAPS = 0,
	SCALER_METHOD_6X2_TAPS = 1,
};

/*
 * yuv2rgb csc coef
 *
 * |coef00, coef01, coef02|
 * |coef10, coef11, coef12|
 * |coef20, coef21, coef32|
 * |D0,     D1,     D2,   |
 */
static const int yuv2rgb[2][2][12] = {
	[DRM_COLOR_YCBCR_LIMITED_RANGE] = {
		[DRM_COLOR_YCBCR_BT601] = {
			1192,    0, 1634,
			1192, -401, -832,
			1192, 2065,    0,
			  16,  128,  128,
		},
		[DRM_COLOR_YCBCR_BT709] = {
			1192,    0, 1835,
			1192, -218, -545,
			1192, 2163,    0,
			  16,  128,  128,
		}
	},
	[DRM_COLOR_YCBCR_FULL_RANGE] = {
		[DRM_COLOR_YCBCR_BT601] = {
			1024,    0, 1435,
			1024, -352, -731,
			1024, 1814,    0,
			   0,  128,  128,
		},
		[DRM_COLOR_YCBCR_BT709] = {
			1024,    0, 1612,
			1024, -191, -479,
			1024, 1900,    0,
			   0,  128,  128,
		}
	},
};

static const u32 plane_formats_full[] = {
	DRM_FORMAT_ARGB8888,
	DRM_FORMAT_ABGR8888,
	DRM_FORMAT_RGBA8888,
	DRM_FORMAT_BGRA8888,
	DRM_FORMAT_XRGB8888,
	DRM_FORMAT_XBGR8888,
	DRM_FORMAT_RGBX8888,
	DRM_FORMAT_BGRX8888,
	DRM_FORMAT_RGB888,
	DRM_FORMAT_BGR888,
	DRM_FORMAT_ARGB1555,
	DRM_FORMAT_ABGR1555,
	DRM_FORMAT_RGBA5551,
	DRM_FORMAT_BGRA5551,
	DRM_FORMAT_RGB565,
	DRM_FORMAT_BGR565,
	DRM_FORMAT_ARGB4444,
	DRM_FORMAT_ABGR4444,
	DRM_FORMAT_RGBA4444,
	DRM_FORMAT_BGRA4444,

	DRM_FORMAT_YUV420,
	DRM_FORMAT_YUV422,
	DRM_FORMAT_YUV444,
	DRM_FORMAT_NV12,
	DRM_FORMAT_NV21,
	DRM_FORMAT_NV16,
	DRM_FORMAT_NV61,
	DRM_FORMAT_YUYV,
	DRM_FORMAT_YVYU,
	DRM_FORMAT_UYVY,
	DRM_FORMAT_VYUY,
};

static const u32 plane_formats_rgb[] = {
	DRM_FORMAT_ARGB8888,
	DRM_FORMAT_ABGR8888,
	DRM_FORMAT_RGBA8888,
	DRM_FORMAT_BGRA8888,
	DRM_FORMAT_XRGB8888,
	DRM_FORMAT_XBGR8888,
	DRM_FORMAT_RGBX8888,
	DRM_FORMAT_BGRX8888,
	DRM_FORMAT_RGB888,
	DRM_FORMAT_BGR888,
	DRM_FORMAT_ARGB1555,
	DRM_FORMAT_ABGR1555,
	DRM_FORMAT_RGBA5551,
	DRM_FORMAT_BGRA5551,
	DRM_FORMAT_RGB565,
	DRM_FORMAT_BGR565,
	DRM_FORMAT_ARGB4444,
	DRM_FORMAT_ABGR4444,
	DRM_FORMAT_RGBA4444,
	DRM_FORMAT_BGRA4444,
};

static const struct artinchip_layer_desc layer_descs[MAX_LAYER_NUM] = {
	{
		.layer_id = 0,
		.pixel_formats = plane_formats_full,
		.num_pixel_formats = ARRAY_SIZE(plane_formats_full),
		.num_rect = 4,
		.max_scaler_width = 2560,
		.capabilities = DRM_ARTINCHIP_PLANE_CAP_ZPOS |
				DRM_ARTINCHIP_PLANE_CAP_CK |
				DRM_ARTINCHIP_PLANE_CAP_ALPHA |
				DRM_ARTINCHIP_PLANE_CAP_RECT,
	}, {
		.layer_id = 1,
		.pixel_formats = plane_formats_full,
		.num_pixel_formats = ARRAY_SIZE(plane_formats_full),
		.num_rect = 4,
		.max_scaler_width = 2048,
		.capabilities = DRM_ARTINCHIP_PLANE_CAP_ZPOS |
				DRM_ARTINCHIP_PLANE_CAP_CK |
				DRM_ARTINCHIP_PLANE_CAP_ALPHA |
				DRM_ARTINCHIP_PLANE_CAP_RECT,
	}, {
		.layer_id = 2,
		.pixel_formats = plane_formats_rgb,
		.num_pixel_formats = ARRAY_SIZE(plane_formats_rgb),
		.num_rect = 4,
		.max_scaler_width = 0,
		.capabilities = DRM_ARTINCHIP_PLANE_CAP_ZPOS |
				DRM_ARTINCHIP_PLANE_CAP_CK |
				DRM_ARTINCHIP_PLANE_CAP_ALPHA |
				DRM_ARTINCHIP_PLANE_CAP_RECT,
	}, {
		.layer_id = 3,
		.pixel_formats = plane_formats_rgb,
		.num_pixel_formats = ARRAY_SIZE(plane_formats_rgb),
		.num_rect = 4,
		.max_scaler_width = 0,
		.capabilities = DRM_ARTINCHIP_PLANE_CAP_ZPOS |
				DRM_ARTINCHIP_PLANE_CAP_CK |
				DRM_ARTINCHIP_PLANE_CAP_ALPHA |
				DRM_ARTINCHIP_PLANE_CAP_RECT,
	},
};

struct mpp_fmt_info {
	u32	drm_fmt;
	u32	mpp_fmt;
};

static const struct mpp_fmt_info mpp_formats[] = {
	{
		.drm_fmt = DRM_FORMAT_ARGB8888,
		.mpp_fmt = MPP_FMT_ARGB_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_ABGR8888,
		.mpp_fmt = MPP_FMT_ABGR_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_RGBA8888,
		.mpp_fmt = MPP_FMT_RGBA_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_BGRA8888,
		.mpp_fmt = MPP_FMT_BGRA_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_XRGB8888,
		.mpp_fmt = MPP_FMT_XRGB_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_XBGR8888,
		.mpp_fmt = MPP_FMT_XBGR_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_RGBX8888,
		.mpp_fmt = MPP_FMT_RGBX_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_BGRX8888,
		.mpp_fmt = MPP_FMT_BGRX_8888,
	},
	{
		.drm_fmt = DRM_FORMAT_RGB888,
		.mpp_fmt = MPP_FMT_RGB_888,
	},
	{
		.drm_fmt = DRM_FORMAT_BGR888,
		.mpp_fmt = MPP_FMT_BGR_888,
	},
	{
		.drm_fmt = DRM_FORMAT_ARGB1555,
		.mpp_fmt = MPP_FMT_ARGB_1555,
	},
	{
		.drm_fmt = DRM_FORMAT_ABGR1555,
		.mpp_fmt = MPP_FMT_ABGR_1555,
	},
	{
		.drm_fmt = DRM_FORMAT_RGBA5551,
		.mpp_fmt = MPP_FMT_RGBA_5551,
	},
	{
		.drm_fmt = DRM_FORMAT_BGRA5551,
		.mpp_fmt = MPP_FMT_BGRA_5551,
	},
	{
		.drm_fmt = DRM_FORMAT_RGB565,
		.mpp_fmt = MPP_FMT_RGB_565,
	},
	{
		.drm_fmt = DRM_FORMAT_BGR565,
		.mpp_fmt = MPP_FMT_BGR_565,
	},
	{
		.drm_fmt = DRM_FORMAT_ARGB4444,
		.mpp_fmt = MPP_FMT_ARGB_4444,
	},
	{
		.drm_fmt = DRM_FORMAT_ABGR4444,
		.mpp_fmt = MPP_FMT_ABGR_4444,
	},
	{
		.drm_fmt = DRM_FORMAT_RGBA4444,
		.mpp_fmt = MPP_FMT_RGBA_4444,
	},
	{
		.drm_fmt = DRM_FORMAT_BGRA4444,
		.mpp_fmt = MPP_FMT_BGRA_4444,
	},
	{
		.drm_fmt = DRM_FORMAT_YUV422,
		.mpp_fmt = MPP_FMT_YUV422P,
	},
	{
		.drm_fmt = DRM_FORMAT_YUV420,
		.mpp_fmt = MPP_FMT_YUV420P,
	},
	{
		.drm_fmt = DRM_FORMAT_YUV444,
		.mpp_fmt = MPP_FMT_YUV444P,
	},
	{
		.drm_fmt = DRM_FORMAT_NV12,
		.mpp_fmt = MPP_FMT_NV12,
	},
	{
		.drm_fmt = DRM_FORMAT_NV21,
		.mpp_fmt = MPP_FMT_NV21,
	},
	{
		.drm_fmt = DRM_FORMAT_NV16,
		.mpp_fmt = MPP_FMT_NV16,
	},
	{
		.drm_fmt = DRM_FORMAT_NV61,
		.mpp_fmt = MPP_FMT_NV61,
	},
	{
		.drm_fmt = DRM_FORMAT_YUYV,
		.mpp_fmt = MPP_FMT_YUYV,
	},
	{
		.drm_fmt = DRM_FORMAT_YVYU,
		.mpp_fmt = MPP_FMT_YVYU,
	},
	{
		.drm_fmt = DRM_FORMAT_UYVY,
		.mpp_fmt = MPP_FMT_UYVY,
	},
	{
		.drm_fmt = DRM_FORMAT_VYUY,
		.mpp_fmt = MPP_FMT_VYUY,
	},
};

enum mpp_pixel_format artinchip_convert_mpp_format(u32 format)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(mpp_formats); ++i)
		if (mpp_formats[i].drm_fmt == format)
			return mpp_formats[i].mpp_fmt;

	DRM_ERROR("unsupported format[%08x]\n", format);
	return MPP_FMT_MAX;
}

static u32 de_qos_reg_value(const struct de_qos_cfg *cfg, int plane)
{
	return QOS_DMAR_LVL0(cfg->wm_low) |
	       QOS_DMAR_LVL1(cfg->wm_high) |
	       QOS_DMAR_QOS0(cfg->qos[plane][0]) |
	       QOS_DMAR_QOS1(cfg->qos[plane][1]) |
	       QOS_DMAR_QOS2(cfg->qos[plane][2]) |
	       QOS_DMAR_OUTSTANDING(cfg->outstanding[plane]);
}

static int
artinchip_plane_atomic_set_property(struct drm_plane *plane,
					  struct drm_plane_state *state,
					  struct drm_property *property,
					  u64 val)
{
	struct artinchip_plane_state *astate = to_artinchip_plane_state(state);
	struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);

	if (property == aplane->props.alpha_en)
		astate->alpha_en = val;
	else if (property == aplane->props.alpha_mode)
		astate->alpha_mode = val;
	else if (property == aplane->props.global_alpha)
		astate->global_alpha = val;
	else if (property == aplane->props.colorkey_en)
		astate->colorkey_en = val;
	else if (property == aplane->props.colorkey)
		astate->colorkey = val;
	else if (property == aplane->props.rect_zpos)
		astate->rect_zpos = val;
	else if (property == aplane->props.kind)
		astate->kind = val;
	else
		return -EINVAL;

	return 0;
}

static int
artinchip_plane_atomic_get_property(struct drm_plane *plane,
					  const struct drm_plane_state *state,
					  struct drm_property *property,
					  u64 *val)
{
	struct artinchip_plane_state *astate = to_artinchip_plane_state(state);
	struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);

	if (property == aplane->props.alpha_en)
		*val = astate->alpha_en;
	else if (property == aplane->props.alpha_mode)
		*val = astate->alpha_mode;
	else if (property == aplane->props.global_alpha)
		*val = astate->global_alpha;
	else if (property == aplane->props.colorkey_en)
		*val = astate->colorkey_en;
	else if (property == aplane->props.colorkey)
		*val = astate->colorkey;
	else if (property == aplane->props.rect_zpos)
		*val = astate->rect_zpos;
	else if (property == aplane->props.kind)
		*val = astate->kind;
	else if (property == aplane->props.layer_id)
		*val = aplane->desc->layer_id;
	else
		return -EINVAL;

	return 0;
}

static struct drm_plane_state *
artinchip_plane_atomic_duplicate_state(struct drm_plane *plane)
{
	struct artinchip_plane_state *state, *old_state;

	if (WARN_ON(!plane->state))
		return NULL;

	old_state = to_artinchip_plane_state(plane->state);

	state = kmemdup(old_state, sizeof(*old_state), GFP_KERNEL);
	if (!state)
		return NULL;

	__drm_atomic_helper_plane_duplicate_state(plane, &state->base);

	return &state->base;
}

static void artinchip_plane_atomic_destroy_state(struct drm_plane *plane,
				    struct drm_plane_state *state)
{
	struct artinchip_plane_state *astate = to_artinchip_plane_state(state);
	__drm_atomic_helper_plane_destroy_state(state);
	kfree(astate);
}

static void artinchip_plane_reset(struct drm_plane *plane)
{
	struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);
	const struct artinchip_layer_desc *desc = aplane->desc;
	struct artinchip_plane_state *state;

	if (plane->state) {
		artinchip_plane_atomic_destroy_state(plane, plane->state);
		plane->state = NULL;
	}

	state = kzalloc(sizeof(*state), GFP_KERNEL);
	if (state == NULL)
		return;

	__drm_atomic_helper_plane_reset(plane, &state->base);

	state->base.pixel_blend_mode = DRM_MODE_BLEND_COVERAGE;
	state->colorkey     = 0;
	state->colorkey_en  = 0;
	state->alpha_en     = 1;
	state->alpha_mode   = DRM_ARTINCHIP_PIXEL_ALPHA_MODE;
	state->global_alpha = 255;
	state->rect_zpos    = aplane->rect_id;

	if (desc->capabilities & DRM_ARTINCHIP_PLANE_CAP_RECT)
		state->kind = DRM_ARTINCHIP_RECT_PLANE;
	else
		state->kind = DRM_ARTINCHIP_LAYER_PLANE;

}

static const struct drm_plane_funcs artinchip_plane_funcs = {
	.update_plane		= drm_atomic_helper_update_plane,
	.disable_plane		= drm_atomic_helper_disable_plane,
	.destroy		= drm_plane_cleanup,
	.reset			= artinchip_plane_reset,
	.atomic_destroy_state	= artinchip_plane_atomic_destroy_state,
	.atomic_duplicate_state	= artinchip_plane_atomic_duplicate_state,
	.atomic_set_property    = artinchip_plane_atomic_set_property,
	.atomic_get_property    = artinchip_plane_atomic_get_property,
};

static bool
artinchip_layer_check_disable(struct disp_port *dp, unsigned int layer_id)
{
	struct artinchip_drm_plane *artinchip_plane;
	bool layer_enabled = false;

	list_for_each_entry(artinchip_plane, &dp->plane_list, list) {
		if (artinchip_plane->desc->layer_id == layer_id)
			if (artinchip_plane->enable)
				layer_enabled = true;
	}

	return !layer_enabled;
}

static struct cmdqlist_node *
artinchip_plane_get_cmdq_maintain_node(struct cmdq_data *cmdq, u32 reg_base)
{
	struct cmdq_client *cmdq_client;
	struct cmdqlist_node *node;

	list_for_each_entry(node, &cmdq->maintain_list, list) {
		if (node->reg_base == reg_base + DE_BASE_ADDRESS)
			return node;
	}

	cmdq_client = cmdq_request_client(cmdq);
	list_for_each_entry(node, &cmdq_client->runqueue, list) {
		if (node->reg_base == reg_base + DE_BASE_ADDRESS)
			return node;
	}

	return NULL;
}

static void
artinchip_plane_update_cmdq_runqueue(struct disp_port *dp,
					struct cmdqlist_node *maintain_node)
{
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdq_client *client;
	struct cmdqlist_node *node, *n;

	client = cmdq_request_client(cmdq);

	list_for_each_entry_safe(node, n, &client->runqueue, list) {
		if (node == maintain_node)
			return;
	}

	list_del(&maintain_node->list);
	cmdq_add_node(client, maintain_node);
}

static void
artinchip_plane_update_qos(struct disp_port *dp, u32 layer_id,
				const struct drm_framebuffer *fb)
{
	const struct de_qos_cfg *cfg;
	struct cmdqlist_node *node;

	node = artinchip_plane_get_cmdq_maintain_node(dp->cmdq,
						QOS_LAYER_P0(layer_id));
	if (!node)
		return;

	cfg = &de_qos_cfgs[fb->format->is_yuv ? DE_QOS_CFG_YUV : DE_QOS_CFG_RGB];

	node->data[0] = de_qos_reg_value(cfg, 0);
	node->data[1] = de_qos_reg_value(cfg, 1);
	node->data[2] = de_qos_reg_value(cfg, 2);
	node->data[3] = 0x70000000;

	artinchip_plane_update_cmdq_runqueue(dp, node);
}

static void
artinchip_layer_enable(struct cmdqlist_node *node, struct disp_port *dp,
				u32 layer_id, struct drm_plane_state *state)
{
	struct drm_display_mode *adjusted_mode = &dp->crtc.state->adjusted_mode;
	struct drm_framebuffer *fb = state->fb;
	enum mpp_pixel_format fmt;
	u32 pre_mul;
	u32 bg_color;
	u32 len = 0;

	u16 hdisplay = adjusted_mode->hdisplay;
	u16 vdisplay = adjusted_mode->vdisplay;

	DRM_DEBUG_ATOMIC("enable layer id: %d\n", layer_id);

	fmt = artinchip_convert_mpp_format(fb->format->format);
	bg_color = fb->format->is_yuv ? 0x80 : 0x00;
	pre_mul = (state->pixel_blend_mode == DRM_MODE_BLEND_COVERAGE) ? 1 : 0;

	node->data[len++] = LAYER_G_ALPHA(255) | LAYER_PRE_MUL_EN(pre_mul) |
			    LAYER_ALPHA_EN(1)  | LAYER_FORMAT(fmt)   |
			    LAYER_ALPHA_MODE(DRM_ARTINCHIP_PIXEL_ALPHA_MODE) |
			    LAYER_EN(1);

	node->data[len++] = LAYER_SIZE_SET(hdisplay, vdisplay);
	node->data[len++] = LAYER_BG_COLOR_SET(0x00, bg_color, bg_color);
	node->data[len++] = LAYER_COLOR_KEY(0x00, 0x00, 0x00);
	node->data[len++] = LAYER_OFFSET_SET(0x00, 0x00);
	node->data[len++] = 0x32100000; /* default rect z order */
}

static void
artinchip_layer_rect_enable(struct cmdqlist_node *node,
		u32 layer_id, struct artinchip_drm_plane *artinchip_plane)
{
	u32 rect_id = artinchip_plane->rect_id;

	DRM_DEBUG_ATOMIC("enable layer%d-rect%d\n", layer_id, rect_id);

	artinchip_plane->enable = true;
	cmdq_node_set_bit(node, LAYER_RECT_CTRL(layer_id), LAYER_RECT_EN(1, rect_id));
}

static void
artinchip_plane_update_buffer(struct cmdqlist_node *node, u32 layer_id,
				struct artinchip_drm_plane *artinchip_plane,
				struct drm_plane_state *state)
{
	struct drm_framebuffer *fb = state->fb;
	const struct drm_format_info *format = fb->format;
	unsigned int rect_id = artinchip_plane->rect_id;
	struct drm_gem_dma_object *gem;
	u32 dx, dy, src_x, src_y, i;
	dma_addr_t paddr;
	u32 reg_addr;

	reg_addr = LAYER_RECT_LOW_ADDR0(layer_id, rect_id);

	src_x = (state->src.x1 >> 16) & ~(format->hsub - 1);
	src_y = (state->src.y1 >> 16) & ~(format->vsub - 1);

	for (i = 0; i < format->num_planes; i++) {
		gem = drm_fb_dma_get_gem_obj(fb, i);

		paddr = gem->dma_addr + fb->offsets[i];

		dx = src_x;
		dy = src_y;

		if (i > 0) {
			dx /= format->hsub;
			dy /= format->vsub;
		}

		paddr += dx * format->cpp[i];
		paddr += dy * fb->pitches[i];

		cmdq_node_write(node, reg_addr + (i * 4), paddr);

		DRM_DEBUG_ATOMIC("Setting %d buffer address %#llx\n", i, paddr);
	}
}

static void
artinchip_plane_update_rect_corrd(struct cmdqlist_node *node,
						u32 layer_id, u32 rect_id,
						u32 src_w, u32 src_h,
						u32 dst_x, u32 dst_y,
						u32 rect_zpos,
						struct drm_framebuffer *fb)
{
	cmdq_node_write(node, LAYER_RECT_INPUT_SIZE(layer_id, rect_id),
			LAYER_RECT_SIZE_SET(src_w, src_h));
	cmdq_node_write(node, LAYER_RECT_STRIDE(layer_id, rect_id),
			LAYER_RECT_STRIDE_SET(fb->pitches[0], fb->pitches[1]));

	cmdq_node_write(node, LAYER_RECT_OFFSET(layer_id, rect_id),
			LAYER_OFFSET_SET(dst_x, dst_y));

	cmdq_node_set_bits(node, LAYER_RECT_CTRL(layer_id),
			   LAYER_RECT_Z_ORDDER_SET_MASK(rect_id),
			   LAYER_RECT_Z_ORDDER_SET(rect_zpos, rect_id));

	DRM_DEBUG_ATOMIC("layer id: %d ,rect-%d input(%dx%d) offset(%d,%d)bytes\n",
				layer_id, rect_id, src_w, src_h, dst_x, dst_y);
	DRM_DEBUG_ATOMIC("rect-%d stride(%d, %d) bytes\n",
				rect_id, fb->pitches[0], fb->pitches[1]);
}

static void
artinchip_plane_update_layer_order(struct disp_port *dp)
{
	struct artinchip_crtc_state *cstate;
	struct cmdqlist_node *node;

	if (!dp->crtc.state)
		return;

	cstate = to_artinchip_crtc_state(dp->crtc.state);
	node = artinchip_plane_get_cmdq_maintain_node(dp->cmdq,
						      COMP_LAYER_ORDER(dp->id));
	if (!node)
		return;

	cmdq_node_write(node, COMP_LAYER_ORDER(dp->id), cstate->layer_order);
	artinchip_plane_update_cmdq_runqueue(dp, node);
}

static void
artinchip_plane_update_layer_corrd(struct disp_port *dp,
					struct cmdqlist_node *node, u32 layer_id,
					const struct artinchip_layer_config *layer)
{
	const struct mpp_size *size = &layer->size;
	const struct mpp_point *point = &layer->point;

	artinchip_plane_update_layer_order(dp);

	cmdq_node_write(node, LAYER_SIZE(layer_id),
			LAYER_SIZE_SET(size->width, size->height));
	cmdq_node_write(node, LAYER_OFFSET(layer_id),
			LAYER_OFFSET_SET(point->x, point->y));

	DRM_DEBUG_ATOMIC("layer-%d size(%dx%d) offset(%d,%d)\n",
			 layer_id, size->width, size->height, point->x, point->y);
}

static void
artinchip_plane_update_csc(struct cmdqlist_node *node, u32 layer_id,
					struct drm_plane_state *new_state)
{
	enum drm_color_encoding color_encoding = new_state->color_encoding;
	enum drm_color_range color_range = new_state->color_range;
	const int *csc_coef;

	csc_coef = yuv2rgb[color_range][color_encoding];

	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 0),
			LAYER_CSC_COEF0_SET(csc_coef[0], csc_coef[1]));
	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 1),
			LAYER_CSC_COEF1_SET(csc_coef[2], csc_coef[3]));
	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 2),
			LAYER_CSC_COEF2_SET(csc_coef[4], csc_coef[5]));
	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 3),
			LAYER_CSC_COEF3_SET(csc_coef[6], csc_coef[7]));
	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 4),
			LAYER_CSC_COEF4_SET(csc_coef[8], csc_coef[9]));
	cmdq_node_write(node, LAYER_CSC_COEF(layer_id, 5),
			LAYER_CSC_COEF5_SET(csc_coef[10], csc_coef[11]));

	cmdq_node_set_bit(node, LAYER_CTRL(layer_id), LAYER_CSC_EN(1));
}

static void
artinchip_plane_update_format(struct disp_port *dp,
					struct cmdqlist_node *node,
					u32 layer_id, u32 rect_id,
					struct artinchip_drm_plane *aplane,
					struct drm_plane_state *new_state,
					struct drm_framebuffer *fb)
{
	struct artinchip_plane_state *astate = to_artinchip_plane_state(new_state);
	const struct drm_format_info *format = fb->format;
	enum mpp_pixel_format mpp_format;

	mpp_format = artinchip_convert_mpp_format(format->format);

	cmdq_node_set_bits(node, LAYER_CTRL(layer_id), LAYER_CTRL_FORMAT_MASK,
			   LAYER_FORMAT(mpp_format));

	if (!astate->alpha_en) {
		cmdq_node_clr_bit(node, LAYER_CTRL(layer_id), LAYER_ALPHA_EN(1));
	} else {
		cmdq_node_set_bit(node, LAYER_CTRL(layer_id), LAYER_ALPHA_EN(1));
		cmdq_node_write(node, LAYER_RECT_ALPHA_CTRL(layer_id, rect_id),
				LAYER_RECT_G_ALPHA(astate->global_alpha) |
				LAYER_RECT_ALPHA_MODE(astate->alpha_mode));
	}

	if (!astate->colorkey_en) {
		cmdq_node_clr_bit(node, LAYER_CTRL(layer_id), LAYER_COLOR_KEY_EN(1));
		cmdq_node_write(node, LAYER_CK(layer_id), 0);
	} else {
		cmdq_node_clr_bit(node, LAYER_CTRL(layer_id), LAYER_COLOR_KEY_EN(1));
		cmdq_node_write(node, LAYER_CK(layer_id), astate->colorkey);
	}

	if (format->is_yuv)
		artinchip_plane_update_csc(node, layer_id, new_state);
	else
		cmdq_node_clr_bit(node, LAYER_CTRL(layer_id), LAYER_CSC_EN(1));

	artinchip_plane_update_qos(dp, layer_id, fb);
}

static inline enum scaler_method
artinchip_plane_get_scaler_method(u32 ratio_h, u32 ratio_v)
{
	if (max(ratio_h, ratio_v) > SCALER_RATIO_2X)
		return SCALER_METHOD_6X2_TAPS;

	return SCALER_METHOD_6X4_TAPS;
}

static void
artinchip_plane_update_scaler(struct cmdqlist_node *node, u32 layer_id,
						u32 channel,
						const struct artinchip_layer_config *layer,
						const struct drm_format_info *format)
{
	const struct mpp_size *scale = &layer->scale;
	enum scaler_method method;
	u32 ratio_h, ratio_v, phase_h, phase_v;
	u32 src_w, src_h, dst_w, dst_h;
	u32 input_w, input_h;

	src_w = layer->size.width;
	src_h = layer->size.height;
	dst_w = layer->scale.width;
	dst_h = layer->scale.height;

	if (channel == 0) {
		input_w = src_w;
		input_h = src_h;
	} else {
		input_w = src_w / format->hsub;
		input_h = src_h / format->vsub;
	}

	DRM_DEBUG_ATOMIC("Scaler channel %d src(%d, %d) input(%d, %d) output(%d, %d)\n",
			  channel, src_w, src_h, input_w, input_h, dst_w, dst_h);

	ratio_h = (input_w << 16) / dst_w;
	ratio_v = (input_h << 16) / dst_h;

	phase_h = (ratio_h >= 65536) ? ((ratio_h >> 1) - 32768) : (ratio_h >> 1);
	phase_v = (ratio_v >= 65536) ? ((ratio_v >> 1) - 32768) : (ratio_v >> 1);

	if (channel == 0) {
		method = artinchip_plane_get_scaler_method(ratio_h, ratio_v);
		cmdq_node_write(node, SCALER_CTRL(layer_id),
				SCALER_METHOD_SET(method) | SCALER_CTRL_EN(1));
		cmdq_node_write(node, SCALER_OUTPUT_SIZE(layer_id),
				SCALER_OUTPUT_SIZE_SET(scale->width, scale->height));

		cmdq_node_write(node, SCALER_CH0_H_INIT_PHASE(layer_id),
				SCALER_PHASE_SET(phase_h));
		cmdq_node_write(node, SCALER_CH0_H_RATIO(layer_id),
				SCALER_RATIO_SET(ratio_h));
		cmdq_node_write(node, SCALER_CH0_V_INIT_PHASE(layer_id),
				SCALER_PHASE_SET(phase_v));
		cmdq_node_write(node, SCALER_CH0_V_RATIO(layer_id),
				SCALER_RATIO_SET(ratio_v));
	} else {
		cmdq_node_write(node, SCALER_CH1_H_INIT_PHASE(layer_id),
				SCALER_PHASE_SET(phase_h));
		cmdq_node_write(node, SCALER_CH1_H_RATIO(layer_id),
				SCALER_RATIO_SET(ratio_h));
		cmdq_node_write(node, SCALER_CH1_V_INIT_PHASE(layer_id),
				SCALER_PHASE_SET(phase_v));
		cmdq_node_write(node, SCALER_CH1_V_RATIO(layer_id),
				SCALER_RATIO_SET(ratio_v));
	}
}

static void
artinchip_plane_disable_scaler(struct cmdqlist_node *node, u32 layer_id)
{
	cmdq_node_write(node, SCALER_CTRL(layer_id), SCALER_CTRL_EN(0));
	cmdq_node_write(node, SCALER_OUTPUT_SIZE(layer_id), 0);

	cmdq_node_write(node, SCALER_CH0_H_INIT_PHASE(layer_id), 0);
	cmdq_node_write(node, SCALER_CH0_H_RATIO(layer_id), 0);
	cmdq_node_write(node, SCALER_CH0_V_INIT_PHASE(layer_id), 0);
	cmdq_node_write(node, SCALER_CH0_V_RATIO(layer_id), 0);
	cmdq_node_write(node, SCALER_CH1_H_INIT_PHASE(layer_id), 0);
	cmdq_node_write(node, SCALER_CH1_H_RATIO(layer_id), 0);
	cmdq_node_write(node, SCALER_CH1_V_INIT_PHASE(layer_id), 0);
	cmdq_node_write(node, SCALER_CH1_V_RATIO(layer_id), 0);
}

static void
artinchip_plane_update_rect(struct disp_port *dp,
				struct cmdqlist_node *node, u32 layer_id,
				struct artinchip_drm_plane *artinchip_plane,
				struct drm_plane_state *new_state)
{
	struct artinchip_plane_state *astate = to_artinchip_plane_state(new_state);
	struct artinchip_crtc_state *cstate =
		to_artinchip_crtc_state(dp->crtc.state);
	struct artinchip_layer_config *layer = &cstate->layer[layer_id];
	struct drm_framebuffer *fb = new_state->fb;
	const struct drm_format_info *format = fb->format;
	u32 rect_id = artinchip_plane->rect_id;
	u32 src_w, src_h;

	src_w = (drm_rect_width(&new_state->src) >> 16) & ~(format->hsub - 1);
	src_h = (drm_rect_height(&new_state->src) >> 16) & ~(format->vsub - 1);

	artinchip_plane_update_rect_corrd(node, layer_id, rect_id, src_w, src_h,
				layer->rect[rect_id].x, layer->rect[rect_id].y,
				astate->rect_zpos, fb);
	artinchip_plane_update_layer_corrd(dp, node, layer_id, layer);

	artinchip_plane_update_format(dp, node, layer_id, rect_id, artinchip_plane,
				new_state, fb);

	if (layer->scale_enable) {
		artinchip_plane_update_scaler(node, layer_id, 0, layer, format);
		artinchip_plane_update_scaler(node, layer_id, 1, layer, format);
	} else {
		artinchip_plane_disable_scaler(node, layer_id);
	}
}

static void
artinchip_layer_disable(struct cmdqlist_node *node, u32 layer_id)
{
	cmdq_node_write(node, LAYER_CTRL(layer_id), 0);
	cmdq_node_write(node, LAYER_SIZE(layer_id), 0);
	cmdq_node_write(node, LAYER_BG_COLOR(layer_id), 0);
	cmdq_node_write(node, LAYER_CK(layer_id), 0);
	cmdq_node_write(node, LAYER_OFFSET(layer_id), 0);
}

static void
artinchip_plane_disable(struct cmdqlist_node *node,
						u32 layer_id, u32 rect_id)
{
	cmdq_node_clr_bit(node, LAYER_RECT_CTRL(layer_id), LAYER_RECT_EN(1, rect_id));

	cmdq_node_write(node, LAYER_RECT_INPUT_SIZE(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_OFFSET(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_STRIDE(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_ALPHA_CTRL(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_LOW_ADDR0(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_LOW_ADDR1(layer_id, rect_id), 0);
	cmdq_node_write(node, LAYER_RECT_LOW_ADDR2(layer_id, rect_id), 0);
}

static void
artinchip_plane_atomic_update(struct drm_plane *plane,
				     struct drm_atomic_state *state)
{
	struct drm_plane_state *new_state = drm_atomic_get_new_plane_state(state,
									   plane);
	struct artinchip_drm_plane *artinchip_plane = to_artinchip_plane(plane);
	struct disp_port *dp = crtc_to_disp_port(new_state->crtc);
	unsigned int layer_id = artinchip_plane->desc->layer_id;
	u32 rect_id = artinchip_plane->rect_id;
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdqlist_node *node;

	node = artinchip_plane_get_cmdq_maintain_node(cmdq, LAYER_CTRL(layer_id));

	if (!new_state->visible) {
		artinchip_plane->enable = false;
		artinchip_plane_disable(node, layer_id, rect_id);

		if (artinchip_layer_check_disable(dp, layer_id))
			artinchip_layer_disable(node, layer_id);

		artinchip_plane_update_layer_order(dp);
		artinchip_plane_update_cmdq_runqueue(dp, node);
		return;
	}

	if (artinchip_layer_check_disable(dp, layer_id))
		artinchip_layer_enable(node, dp, layer_id, new_state);

	if (!artinchip_plane->enable)
		artinchip_layer_rect_enable(node, layer_id, artinchip_plane);

	artinchip_plane_update_rect(dp, node, layer_id, artinchip_plane, new_state);

	artinchip_plane_update_buffer(node, layer_id, artinchip_plane, new_state);

	artinchip_plane_update_cmdq_runqueue(dp, node);

	DRM_DEBUG_ATOMIC("Updated ArtInChip Plane\n");
}

static int
artinchip_plane_atomic_check(struct drm_plane *plane,
				     struct drm_atomic_state *state)
{
	struct drm_plane_state *new_plane_state = drm_atomic_get_new_plane_state(state,
										 plane);
	struct artinchip_drm_plane *aplane = to_artinchip_plane(plane);
	struct drm_framebuffer *fb = new_plane_state->fb;
	struct drm_crtc_state *crtc_state;
	struct drm_rect src;
	int min_scale, max_scale;
	enum mpp_pixel_format format;

	if (!new_plane_state->fb || WARN_ON(!new_plane_state->crtc))
		return 0;

	crtc_state = drm_atomic_get_existing_crtc_state(state,
							new_plane_state->crtc);
	if (WARN_ON(!crtc_state))
		return -EINVAL;

	/* nothing to check when disabling or disabled */
	if (!crtc_state->enable)
		return 0;

	format = artinchip_convert_mpp_format(fb->format->format);
	if (format == MPP_FMT_MAX)
		return -EINVAL;

	src = drm_plane_state_src(new_plane_state);
	if (drm_rect_width(&src) & ((fb->format->hsub << 16) - 1) ||
	    drm_rect_height(&src) & ((fb->format->vsub << 16) - 1))
		return -EINVAL;

	if (aplane->desc->max_scaler_width) {
		min_scale = DE_SCALER_SCALE_MIN;
		max_scale = DE_SCALER_SCALE_MAX;
	} else {
		min_scale = DRM_PLANE_NO_SCALING;
		max_scale = DRM_PLANE_NO_SCALING;
	}

	return drm_atomic_helper_check_plane_state(new_plane_state,
						   crtc_state,
						   min_scale, max_scale,
						   true, true);
}

static void
artinchip_plane_atomic_disable(struct drm_plane *plane,
					  struct drm_atomic_state *state)
{
	struct drm_plane_state *oldstate = drm_atomic_get_old_plane_state(state,
									  plane);
	struct artinchip_drm_plane *artinchip_plane = to_artinchip_plane(plane);
	struct disp_port *dp = crtc_to_disp_port(oldstate->crtc);
	u32 layer_id = artinchip_plane->desc->layer_id;
	u32 rect_id = artinchip_plane->rect_id;
	struct cmdqlist_node *node;

	DRM_DEBUG_ATOMIC("disable layer_id %d, rect_id %d\n", layer_id, rect_id);

	node = artinchip_plane_get_cmdq_maintain_node(dp->cmdq,	LAYER_CTRL(layer_id));

	artinchip_plane->enable = false;
	artinchip_plane_disable(node, layer_id, rect_id);

	if (artinchip_layer_check_disable(dp, layer_id))
		artinchip_layer_disable(node, layer_id);

	artinchip_plane_update_layer_order(dp);
	artinchip_plane_update_cmdq_runqueue(dp, node);
}

static const struct drm_plane_helper_funcs artinchip_plane_helper_funcs = {
	.atomic_update		= artinchip_plane_atomic_update,
	.atomic_check		= artinchip_plane_atomic_check,
	.atomic_disable		= artinchip_plane_atomic_disable,
};

static const struct drm_prop_enum_list artinchip_plane_enum_list[] = {
	{ DRM_ARTINCHIP_RECT_PLANE,  "Rect"  },
	{ DRM_ARTINCHIP_LAYER_PLANE, "Layer" },
};

static int
artinchip_plane_create_properties(struct drm_device *dev,
				struct artinchip_drm_plane *plane,
				const struct artinchip_layer_desc *desc)
{
	u32 supported_encodings, supported_ranges;
	struct drm_property *prop;
	int err;

	supported_encodings = BIT(DRM_COLOR_YCBCR_BT601) |
			      BIT(DRM_COLOR_YCBCR_BT709);

	supported_ranges = BIT(DRM_COLOR_YCBCR_LIMITED_RANGE) |
			   BIT(DRM_COLOR_YCBCR_FULL_RANGE);

	err = drm_plane_create_color_properties(&plane->base,
					   supported_encodings,
					   supported_ranges,
					   DRM_COLOR_YCBCR_BT601,
					   DRM_COLOR_YCBCR_LIMITED_RANGE);
	if (err) {
		DRM_DEV_ERROR(dev->dev, "Couldn't add encoding and range properties!\n");
		return err;
	}

	err = drm_plane_create_blend_mode_property(&plane->base,
						   BIT(DRM_MODE_BLEND_PREMULTI) |
						   BIT(DRM_MODE_BLEND_COVERAGE));
	if (err)
		return err;

	prop = drm_property_create_bool(dev, 0, "alpha_en");
	if (!prop)
		return -ENOMEM;
	plane->props.alpha_en = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.alpha_en,
				   1);

	prop = drm_property_create_range(dev, 0, "alpha_mode", 0, 2);
	if (!prop)
		return -ENOMEM;
	plane->props.alpha_mode = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.alpha_mode,
				   DRM_ARTINCHIP_PIXEL_ALPHA_MODE);

	prop = drm_property_create_range(dev, 0, "global_alpha", 0, 0xFF);
	if (!prop)
		return -ENOMEM;
	plane->props.global_alpha = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.global_alpha,
				   0xFF);

	prop = drm_property_create_bool(dev, 0, "colorkey_en");
	if (!prop)
		return -ENOMEM;
	plane->props.colorkey_en = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.colorkey_en,
				   0);

	prop = drm_property_create_range(dev, 0, "colorkey", 0, 0xffffff);
	if (!prop)
		return -ENOMEM;
	plane->props.colorkey = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.colorkey,
				   0);

	prop = drm_property_create_enum(dev, 0, "kind",
				artinchip_plane_enum_list,
				ARRAY_SIZE(artinchip_plane_enum_list));
	if (!prop)
		return -ENOMEM;
	plane->props.kind = prop;

	if (desc->capabilities & DRM_ARTINCHIP_PLANE_CAP_RECT) {
		prop = drm_property_create_range(dev, 0, "rect_zpos", 0, MAX_RECT_NUM - 1);
		if (!prop)
			return -ENOMEM;
		plane->props.rect_zpos = prop;
		drm_object_attach_property(&plane->base.base,
					   plane->props.rect_zpos,
					   plane->rect_id);

		drm_object_attach_property(&plane->base.base,
					   plane->props.kind,
					   DRM_ARTINCHIP_RECT_PLANE);
	} else {
		drm_object_attach_property(&plane->base.base,
					   plane->props.kind,
					   DRM_ARTINCHIP_LAYER_PLANE);
	}

	prop = drm_property_create_range(dev, DRM_MODE_PROP_IMMUTABLE,
					 "layer_id", 0, MAX_LAYER_NUM - 1);
	if (!prop)
		return -ENOMEM;
	plane->props.layer_id = prop;
	drm_object_attach_property(&plane->base.base,
				   plane->props.layer_id,
				   desc->layer_id);

	return 0;
}

static struct artinchip_drm_plane *
artinchip_plane_init_one(struct drm_device *drm_dev,
				const struct artinchip_layer_desc *desc,
				unsigned int index, enum drm_plane_type type,
				int possible_crtcs)
{
	struct artinchip_drm_plane *artinchip_plane;
	int err;

	artinchip_plane = devm_kzalloc(drm_dev->dev, sizeof(*artinchip_plane), GFP_KERNEL);
	if (!artinchip_plane)
		return ERR_PTR(-ENOMEM);

	err = drm_universal_plane_init(drm_dev, &artinchip_plane->base,
				       possible_crtcs,
				       &artinchip_plane_funcs,
				       desc->pixel_formats,
				       desc->num_pixel_formats,
				       NULL, type, "layer%d-rect%d",
				       desc->layer_id, index);
	if (err) {
		DRM_DEV_ERROR(drm_dev->dev, "failed to initialize plane\n");
		return ERR_PTR(-EINVAL);
	}

	drm_plane_helper_add(&artinchip_plane->base, &artinchip_plane_helper_funcs);
	artinchip_plane->desc = desc;

	INIT_LIST_HEAD(&artinchip_plane->list);

	return artinchip_plane;
}

static int artinchip_layer_rect_init(struct drm_device *drm_dev,
				const struct artinchip_layer_desc *desc,
				unsigned int possible_crtcs, unsigned int index,
				struct disp_port *dp, enum drm_plane_type type)
{
	struct artinchip_drm_plane *artinchip_plane;
	int err;

	artinchip_plane = artinchip_plane_init_one(drm_dev, desc, index,
						   type, possible_crtcs);
	if (IS_ERR(artinchip_plane))
		return -EINVAL;

	list_add_tail(&artinchip_plane->list, &dp->plane_list);
	artinchip_plane->rect_id = index;

	err = artinchip_plane_create_properties(drm_dev, artinchip_plane, desc);
	if (err) {
		DRM_DEV_ERROR(drm_dev->dev, "Failed to create plane properties\n");
		return err;
	}

	return 0;
}

static int artinchip_layer_init(struct drm_device *drm_dev,
				struct disp_port *dp, unsigned int index,
				unsigned int possible_crtcs)
{
	const struct artinchip_layer_desc *desc = &layer_descs[index];
	bool is_primary_layer = dp->primary_layer == index;
	unsigned int num_rect = desc->num_rect;
	enum drm_plane_type type;
	int ret, i;

	for (i = 0; i < num_rect; i++) {
		if (i == 0 && is_primary_layer)
			type = DRM_PLANE_TYPE_PRIMARY;
		else
			type = DRM_PLANE_TYPE_OVERLAY;

		ret = artinchip_layer_rect_init(drm_dev, desc, possible_crtcs,
						i, dp, type);
		if (ret)
			return -EINVAL;
	}
	return 0;
}

int artinchip_de_port_layers_init(struct drm_device *drm_dev,
				struct artinchip_de *de, int possible_crtcs)
{
	struct disp_port *dp = &de->ports[possible_crtcs];
	struct cmdq_data *cmdq = dp->cmdq;
	struct cmdqlist_node *node;
	const struct de_qos_cfg *cfg;
	int ret, i;

	cfg = &de_qos_cfgs[DE_QOS_CFG_YUV];
	for (i = 0; i < MAX_LAYER_NUM; i++) {
		if (!(BIT(i) & dp->layer_mask))
			continue;

		ret = artinchip_layer_init(drm_dev, dp, i, 1 << possible_crtcs);
		if (ret) {
			DRM_DEV_ERROR(drm_dev->dev, "Failed to init Layer (%d)\n", i);
			return ret;
		}

		node = cmdq_get_freelist(cmdq);
		node->reg_base = LAYER_CTRL(i) + DE_BASE_ADDRESS;
		node->len = 74; /* update layer reg 0x0 - 0x124 once */
		node->enable = 1;
		node->flags = CMDQ_NODE_MAINTAIN;
		list_add_tail(&node->list, &cmdq->maintain_list);

		node = cmdq_get_freelist(cmdq);
		node->reg_base = QOS_LAYER_P0(i) + DE_BASE_ADDRESS;
		node->len = 4;
		node->enable = 1;
		node->flags = CMDQ_NODE_MAINTAIN;
		node->data[0] = de_qos_reg_value(cfg, 0);
		node->data[1] = de_qos_reg_value(cfg, 1);
		node->data[2] = de_qos_reg_value(cfg, 2);
		/* QOS_LAYER_HIST keeps its default value */
		node->data[3] = 0x70000000;
		list_add_tail(&node->list, &cmdq->maintain_list);
	}

	node = cmdq_get_freelist(cmdq);
	node->reg_base = COMP_LAYER_ORDER(dp->id) + DE_BASE_ADDRESS;
	node->len = 0;

	node->data[node->len++] = artinchip_de_default_layer_order(dp);

	node->enable = 1;
	node->flags = CMDQ_NODE_MAINTAIN;
	list_add_tail(&node->list, &cmdq->maintain_list);

	return 0;
}
