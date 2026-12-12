// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <display.h>
#include <dm.h>
#include <clk.h>
#include <reset.h>
#include <linux/ioport.h>
#include <dt-bindings/display/artinchip,aic-disp.h>

#include "artinchip_com.h"
#include "hw/artinchip_de_hw.h"

struct aic_de_dither {
	unsigned int enable;
	unsigned int red_bitdepth;
	unsigned int green_bitdepth;
	unsigned int blue_bitdepth;
};

#define AIC_DE_MAX_PORTS	2

struct aic_de_port {
	struct fb_videomode vm;
	bool vm_flag;
	struct aic_panel *panel;
	struct aic_de_dither dither;
	struct clk pclk;
	u32 port_id;
	u32 layer_id;
	u32 layer_mask;
	u32 csc_color_space;
	bool csc_en;
};

struct aic_de_priv {
	/* de_funcs must be the first member */
	struct de_funcs funcs;
	struct udevice *dev;
	struct aic_de_port ports[AIC_DE_MAX_PORTS];
	int n_ports;
	int cur;
	void __iomem *regs;
	struct reset_ctl reset;
	struct clk mclk;
	ulong mclk_rate;
	bool prepared;
};

static struct aic_de_priv *g_aic_de_priv;

static struct aic_de_priv *aic_de_request_drvdata(void)
{
	return g_aic_de_priv;
}

static void aic_de_release_drvdata(void)
{
}

static struct aic_de_port *aic_de_cur_port(struct aic_de_priv *priv)
{
	if (priv->cur < 0 || priv->cur >= priv->n_ports) {
		debug("%s: no display port selected\n", __func__);
		return NULL;
	}

	return &priv->ports[priv->cur];
}

static int aic_de_set_mode(struct aic_panel *panel, struct fb_videomode *vm)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	struct aic_de_port *cd = aic_de_cur_port(priv);
	int disp_dither = panel->disp_dither;

	if (!cd) {
		aic_de_release_drvdata();
		return -EINVAL;
	}

	memcpy(&cd->vm, vm, sizeof(*vm));
	cd->vm_flag = true;
	cd->panel = panel;

	switch (disp_dither) {
	case DITHER_RGB565:
		cd->dither.red_bitdepth = 5;
		cd->dither.green_bitdepth = 6;
		cd->dither.blue_bitdepth = 5;
		cd->dither.enable = 1;
		break;
	case DITHER_RGB666:
		cd->dither.red_bitdepth = 6;
		cd->dither.green_bitdepth = 6;
		cd->dither.blue_bitdepth = 6;
		cd->dither.enable = 1;
		break;
	default:
		memset(&cd->dither, 0, sizeof(cd->dither));
		break;
	}

	aic_de_release_drvdata();
	return 0;
}

static int aic_de_clk_enable(void)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	struct aic_de_port *cd = aic_de_cur_port(priv);
	int ret;

	if (!cd) {
		aic_de_release_drvdata();
		return -EINVAL;
	}

	ret = clk_set_rate(&priv->mclk, priv->mclk_rate);
	if (ret)
		debug("Failed to set DE mclk %ld\n", priv->mclk_rate);

	ret = reset_deassert(&priv->reset);
	if (ret) {
		debug("%s: Couldn't deassert reset\n", __func__);
		aic_de_release_drvdata();
		return ret;
	}

	ret = clk_enable(&priv->mclk);
	if (ret) {
		debug("%s: Couldn't enable mclk\n", __func__);
		aic_de_release_drvdata();
		return ret;
	}

	if (!priv->prepared) {
		if (!aic_display_is_active()) {
			ret = de_top_enable(priv->regs);
			if (ret) {
				aic_de_release_drvdata();
				return ret;
			}
		}
		priv->prepared = true;
	}

	de_port_layer_select(priv->regs, cd->port_id, cd->layer_mask);

	aic_de_release_drvdata();
	return 0;
}

static int aic_de_clk_disable(void)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();

	clk_disable(&priv->mclk);
	reset_assert(&priv->reset);
	priv->prepared = false;

	aic_de_release_drvdata();
	return 0;
}

static u32 aic_de_set_layer_order(struct aic_de_port *cd)
{
	u32 order = cd->layer_id & 0xf;
	u32 zpos = 1;
	u32 i;

	for (i = 0; i < MAX_LAYER_NUM; i++) {
		if (i == cd->layer_id || !(cd->layer_mask & BIT(i)))
			continue;

		order |= (i & 0xf) << (zpos * 4);
		zpos++;
	}

	return order;
}

static int aic_de_timing_enable(void)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	struct aic_de_port *cd = aic_de_cur_port(priv);
	u32 active_w, active_h, hfp, hbp, vfp, vbp, hsync, vsync;
	bool h_pol, v_pol;
	int ret;

	if (!cd) {
		aic_de_release_drvdata();
		return -EINVAL;
	}

	if (!cd->vm_flag) {
		debug("%s: videomode isn't init\n", __func__);
		aic_de_release_drvdata();
		return -EINVAL;
	}

	if (cd->pclk.dev) {
		ret = clk_enable(&cd->pclk);
		if (ret) {
			debug("%s: Couldn't enable pclk\n", __func__);
			aic_de_release_drvdata();
			return ret;
		}
	}

	active_w = cd->vm.xres;
	active_h = cd->vm.yres;
	hfp = cd->vm.right_margin;
	hbp = cd->vm.left_margin;
	vfp = cd->vm.lower_margin;
	vbp = cd->vm.upper_margin;
	hsync = cd->vm.hsync_len;
	vsync = cd->vm.vsync_len;
	h_pol = !!(cd->vm.flag & DISPLAY_FLAGS_HSYNC_HIGH);
	v_pol = !!(cd->vm.flag & DISPLAY_FLAGS_VSYNC_HIGH);

	de_composer_config(priv->regs, cd->port_id, active_w, active_h,
			   aic_de_set_layer_order(cd));
	de_config_timing(priv->regs, cd->port_id,
			    active_w, active_h, hfp, hbp, vfp, vbp,
			    hsync, vsync, h_pol, v_pol);

	if (cd->dither.enable)
		de_set_dither(priv->regs, cd->port_id,
				 cd->dither.red_bitdepth,
				 cd->dither.green_bitdepth,
				 cd->dither.blue_bitdepth, 1);
	else
		de_set_dither(priv->regs, cd->port_id, 0, 0, 0, 0);

	if (cd->csc_en)
		de_set_csc(priv->regs, cd->port_id, cd->csc_color_space);

	de_config_update_enable(priv->regs, cd->port_id);
	de_timing_enable(priv->regs, cd->port_id,
			 !!(cd->vm.flag & DISPLAY_FLAGS_INTERLACED), 1);

	aic_de_release_drvdata();
	return 0;
}

static int config_ui_layer_rect(struct aic_de_priv *priv,
				struct aic_de_port *cd,
				struct aicfb_layer_data *layer_data)
{
	enum aic_pixel_format format = layer_data->buf.format;
	u32 in_w = (u32)layer_data->buf.size.width;
	u32 in_h = (u32)layer_data->buf.size.height;
	u32 stride0 = layer_data->buf.stride[0];
	u32 addr0 = layer_data->buf.phy_addr[0];
	u32 x_offset = layer_data->pos.x;
	u32 y_offset = layer_data->pos.y;
	u32 crop_en = layer_data->buf.crop_en;
	u32 crop_x = layer_data->buf.crop.x;
	u32 crop_y = layer_data->buf.crop.y;
	u32 crop_w = layer_data->buf.crop.width;
	u32 crop_h = layer_data->buf.crop.height;
	u32 rect_id = layer_data->rect_id;

	switch (format) {
	case AIC_FMT_ARGB_8888:
	case AIC_FMT_ABGR_8888:
	case AIC_FMT_RGBA_8888:
	case AIC_FMT_BGRA_8888:
	case AIC_FMT_XRGB_8888:
	case AIC_FMT_XBGR_8888:
	case AIC_FMT_RGBX_8888:
	case AIC_FMT_BGRX_8888:
		if (crop_en) {
			addr0 += crop_x * 4 + crop_y * stride0;
			in_w = crop_w;
			in_h = crop_h;
		}
		break;
	case AIC_FMT_RGB_888:
	case AIC_FMT_BGR_888:
		if (crop_en) {
			addr0 += crop_x * 3 + crop_y * stride0;
			in_w = crop_w;
			in_h = crop_h;
		}
		break;
	case AIC_FMT_ARGB_1555:
	case AIC_FMT_ABGR_1555:
	case AIC_FMT_RGBA_5551:
	case AIC_FMT_BGRA_5551:
	case AIC_FMT_RGB_565:
	case AIC_FMT_BGR_565:
	case AIC_FMT_ARGB_4444:
	case AIC_FMT_ABGR_4444:
	case AIC_FMT_RGBA_4444:
	case AIC_FMT_BGRA_4444:
		if (crop_en) {
			addr0 += crop_x * 2 + crop_y * stride0;
			in_w = crop_w;
			in_h = crop_h;
		}
		break;
	default:
		debug("invalid ui layer format: %d\n", format);
		return -EINVAL;
	}

	de_layer_config(priv->regs, cd->layer_id, rect_id, format,
			   in_w, in_h, x_offset, y_offset, stride0, addr0);
	return 0;
}

static int aic_de_update_layer_config(struct aicfb_layer_data *layer_data)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	struct aic_de_port *cd = aic_de_cur_port(priv);
	int ret;

	if (!cd) {
		aic_de_release_drvdata();
		return -EINVAL;
	}

	ret = config_ui_layer_rect(priv, cd, layer_data);
	if (ret) {
		debug("ui layer rect config err\n");
		aic_de_release_drvdata();
		return ret;
	}

	de_config_update_enable(priv->regs, cd->port_id);

	aic_de_release_drvdata();
	return 0;
}

static ulong aic_de_pixclk_rate(void)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	struct aic_de_port *cd = aic_de_cur_port(priv);
	ulong rate = cd ? cd->vm.pixclock : 0;

	aic_de_release_drvdata();
	return rate;
}

static int aic_de_pixclk_enable(void)
{
	/* The pixel rate is programmed by the display interface driver */
	return 0;
}

static void aic_de_parse_csc(ofnode port, struct aic_de_port *cd)
{
	ofnode ep, remote;
	u32 phandle;

	ep = ofnode_first_subnode(port);
	if (!ofnode_valid(ep))
		return;

	if (ofnode_read_u32(ep, "remote-endpoint", &phandle))
		return;

	remote = ofnode_get_by_phandle(phandle);
	if (!ofnode_valid(remote))
		return;

	/* csc-color-space sits on the encoder node above the endpoint */
	for (remote = ofnode_get_parent(remote);
	     ofnode_valid(remote);
	     remote = ofnode_get_parent(remote)) {
		if (!ofnode_read_u32(remote, "csc-color-space",
				     &cd->csc_color_space))
			break;
	}

	if (!ofnode_valid(remote))
		return;

	if (cd->csc_color_space > DE_CSC_BT709_FULL) {
		printf("DE-CSC: invalid csc-color-space %u on %s\n",
		       cd->csc_color_space, ofnode_get_name(remote));
		return;
	}

	printf("DE-CSC: port %d -> %s, csc-color-space=%u\n",
	       cd->port_id, ofnode_get_name(remote), cd->csc_color_space);
	cd->csc_en = true;
}

/* The display-subsystem node whose port list the DE must serve */
static ofnode aic_de_get_subsystem(ofnode de)
{
	ofnode parent, dss;

	parent = ofnode_get_parent(de);
	if (!ofnode_valid(parent))
		return ofnode_null();

	ofnode_for_each_subnode(dss, parent) {
		if (ofnode_device_is_compatible(dss,
						 "artinchip,display-subsystem"))
			return dss;
	}

	return ofnode_null();
}

static int aic_de_parse_ports(struct udevice *dev, struct aic_de_priv *priv)
{
	ofnode dss;
	struct ofnode_phandle_args args;
	int i, count;

	dss = aic_de_get_subsystem(dev_ofnode(dev));
	if (!ofnode_valid(dss)) {
		debug("Failed to find the display-subsystem\n");
		return -ENODEV;
	}

	count = ofnode_count_phandle_with_args(dss, "ports", NULL, 0);
	if (count < 0)
		return count;

	for (i = 0; i < count && priv->n_ports < AIC_DE_MAX_PORTS; i++) {
		struct aic_de_port *cd;
		u32 id = 0;

		if (ofnode_parse_phandle_with_args(dss, "ports", NULL, 0, i,
						   &args))
			continue;

		if (!ofnode_valid(args.node) || !ofnode_is_available(args.node))
			continue;

		if (ofnode_read_u32(args.node, "reg", &id))
			continue;

		cd = &priv->ports[priv->n_ports];
		cd->port_id = id;
		cd->layer_id = 0;
		cd->layer_mask = BIT(0);
		ofnode_read_u32(args.node, "aic,layer-mask", &cd->layer_mask);
		ofnode_read_u32(args.node, "aic,primary-layer", &cd->layer_id);

		if (!(cd->layer_mask & BIT(cd->layer_id))) {
			debug("primary layer %u not in mask %#x\n",
			      cd->layer_id, cd->layer_mask);
			continue;
		}

		aic_de_parse_csc(args.node, cd);
		priv->n_ports++;
	}

	if (!priv->n_ports) {
		debug("No usable display port in 'ports'\n");
		return -ENODEV;
	}

	priv->cur = 0;
	debug("%s: %d display port(s)\n", __func__, priv->n_ports);
	return 0;
}

static int aic_de_parse_dt(struct udevice *dev)
{
	struct aic_de_priv *priv = dev_get_priv(dev);
	int ret;

	ret = ofnode_read_u32(dev_ofnode(dev), "mclk",
			      (u32 *)&priv->mclk_rate);
	if (ret) {
		debug("Can't parse DE mclk rate\n");
		return -EINVAL;
	}

	return aic_de_parse_ports(dev, priv);
}

static int aic_de_select_port(int port_id)
{
	struct aic_de_priv *priv = aic_de_request_drvdata();
	int i;

	if (!priv)
		return -ENODEV;

	for (i = 0; i < priv->n_ports; i++) {
		if (priv->ports[i].port_id == port_id) {
			priv->cur = i;
			return 0;
		}
	}

	debug("%s: no such display port %d\n", __func__, port_id);
	return -ENODEV;
}

#ifndef CONFIG_SPL_BUILD
bool aic_display_is_active(void)
{
	struct aic_de_priv *priv = g_aic_de_priv;
	int i;

	if (!priv || !(readl(priv->regs + DE_CTRL) & DE_CTRL_EN))
		return false;

	/* DE_CTRL_EN alone also matches a half initialised DE. */
	for (i = 0; i < MAX_PORT_NUM; i++)
		if (readl(priv->regs + OUT_TIMING_CTRL(i)) & TIMING_EN)
			return true;

	return false;
}
#endif

static int aic_de_register_funcs(struct aic_de_priv *priv)
{
	priv->funcs.set_mode = aic_de_set_mode;
	priv->funcs.clk_enable = aic_de_clk_enable;
	priv->funcs.clk_disable = aic_de_clk_disable;
	priv->funcs.timing_enable = aic_de_timing_enable;
	priv->funcs.update_layer_config = aic_de_update_layer_config;
	priv->funcs.pixclk_rate = aic_de_pixclk_rate;
	priv->funcs.pixclk_enable = aic_de_pixclk_enable;
	priv->funcs.select_port = aic_de_select_port;
	return 0;
}

static int aic_de_probe(struct udevice *dev)
{
	struct aic_de_priv *priv = dev_get_priv(dev);
	char pix_name[8];
	int i, ret;

	priv->dev = dev;
	g_aic_de_priv = priv;
	priv->cur = -1;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	ret = clk_get_by_name(dev, "de0", &priv->mclk);
	if (ret) {
		debug("Couldn't get de0 clock\n");
		return ret;
	}

	ret = aic_de_parse_dt(dev);
	if (ret)
		return ret;

	for (i = 0; i < priv->n_ports; i++) {
		snprintf(pix_name, sizeof(pix_name), "pix%u",
			 priv->ports[i].port_id);
		if (clk_get_by_name(dev, pix_name, &priv->ports[i].pclk))
			debug("No %s clock on the DE node\n", pix_name);
	}

	ret = reset_get_by_name(dev, "de0", &priv->reset);
	if (ret) {
		debug("Couldn't get de0 reset\n");
		return ret;
	}

	aic_de_register_funcs(priv);
	return 0;
}

static const struct udevice_id aic_de_match_ids[] = {
	{ .compatible = "artinchip,aic-de-v2.0" },
	{ /* sentinel */ },
};

U_BOOT_DRIVER(artinchip_de) = {
	.name      = "artinchip_de",
	.id        = UCLASS_DISPLAY,
	.of_match  = aic_de_match_ids,
	.probe     = aic_de_probe,
	.priv_auto = sizeof(struct aic_de_priv),
};
