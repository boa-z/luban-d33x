// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co.,Ltd
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <dm.h>
#include <dm/uclass-internal.h>
#include <dm/device_compat.h>
#include <display.h>
#include <fdtdec.h>
#include <video.h>
#include <linux/fb.h>
#include <asm/types.h>
#include <cpu_func.h>
#include <init.h>
#include "artinchip_com.h"

DECLARE_GLOBAL_DATA_PTR;

#define DSS_ON	1
#define DSS_OFF	0

#define AIC_DSS_MAX_PORTS	2

struct aic_dss_port {
	struct udevice *di_dev;
	struct udevice *panel_dev;
	struct di_funcs *di;
	struct aic_panel *panel;
	ofnode de_port;
	u32 port_id;
	struct fb_videomode vm;
};

struct aic_dss_priv {
	phys_addr_t fb_start;

	struct udevice *de_dev;
	struct de_funcs *de;

	struct aic_dss_port ports[AIC_DSS_MAX_PORTS];
	int n_ports;
};

static struct aicfb_format aic_dss_format_lists[] = {
	{"a8r8g8b8", 32, {16, 8}, {8, 8}, {0, 8}, {24, 8}, AIC_FMT_ARGB_8888},
	{"a8b8g8r8", 32, {0, 8}, {8, 8}, {16, 8}, {24, 8}, AIC_FMT_ABGR_8888},
	{"x8r8g8b8", 32, {16, 8}, {8, 8}, {0, 8}, {0, 0}, AIC_FMT_XRGB_8888},
	{"r8g8b8", 24, {16, 8}, {8, 8}, {0, 8}, {0, 0}, AIC_FMT_RGB_888},
	{"r5g6b5", 16, {11, 5}, {5, 6}, {0, 5}, {0, 0}, AIC_FMT_RGB_565},
	{"a1r5g5b5", 16, {10, 5}, {5, 5}, {0, 5}, {15, 1}, AIC_FMT_ARGB_1555},
};

static int get_dev_by_port(ofnode node, enum uclass_id id,
							struct udevice **devp)
{
	ofnode endpoint, remote;
	u32 remote_phandle;
	struct udevice *dev = NULL;
	int ret;

	*devp = NULL;
	endpoint = ofnode_first_subnode(node);

	ret = ofnode_read_u32(endpoint, "remote-endpoint", &remote_phandle);
	if (ret)
		return ret;

	remote = ofnode_get_by_phandle(remote_phandle);
	if (!ofnode_valid(remote))
		return -EINVAL;

	while (ofnode_valid(remote)) {
		remote = ofnode_get_parent(remote);
		if (!ofnode_valid(remote)) {
			debug("%s: no UCLASS for remote-endpoint\n", __func__);
			return -EINVAL;
		}

		uclass_get_device_by_ofnode(id, remote, &dev);
		if (dev) {
			*devp = dev;
			debug("Found device: %s\n", dev_read_name(dev));
			break;
		}
	};
	return 0;
}

/* Collect every available port of the display-subsystem: dss { ports = ... } */
static int aic_dss_enum_ports(struct udevice *dev)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	ofnode dss = dev_ofnode(dev);
	struct ofnode_phandle_args args;
	int i, count;

	count = ofnode_count_phandle_with_args(dss, "ports", NULL, 0);
	if (count < 0) {
		dev_err(dev, "Failed to find 'ports'\n");
		return -ENODEV;
	}

	for (i = 0; i < count && priv->n_ports < AIC_DSS_MAX_PORTS; i++) {
		struct aic_dss_port *port;

		if (ofnode_parse_phandle_with_args(dss, "ports", NULL, 0, i,
						   &args))
			continue;

		if (!ofnode_valid(args.node) || !ofnode_is_available(args.node))
			continue;

		port = &priv->ports[priv->n_ports++];
		port->de_port = args.node;
		ofnode_read_u32(args.node, "reg", &port->port_id);
	}

	if (!priv->n_ports) {
		dev_err(dev, "Failed to find an enabled display port\n");
		return -ENODEV;
	}

	debug("%s(%s): %d display port(s)\n", __func__, dev_read_name(dev),
	      priv->n_ports);
	return 0;
}

static int aic_dss_find_de(struct udevice *dev)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	ofnode port, node;

	port = priv->ports[0].de_port;
	for (node = port; ofnode_valid(node); node = ofnode_get_parent(node)) {
		if (!uclass_get_device_by_ofnode(UCLASS_DISPLAY, node,
						 &priv->de_dev))
			break;
	}

	if (!priv->de_dev) {
		dev_err(dev, "Failed to find the display engine above %s\n",
			ofnode_get_name(port));
		return -ENODEV;
	}

	priv->de = dev_get_priv(priv->de_dev);
	return 0;
}

static ofnode aic_dss_get_port(struct udevice *dev, const char *name)
{
	ofnode port, ports;

	port = dev_read_subnode(dev, name);
	if (ofnode_valid(port))
		return port;

	ports = dev_read_subnode(dev, "ports");
	if (ofnode_valid(ports)) {
		port = ofnode_find_subnode(ports, name);
		if (ofnode_valid(port))
			return port;
	}

	return ofnode_null();
}

static int aic_dss_find_di(struct udevice *dev, int i)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	struct aic_dss_port *port = &priv->ports[i];
	int ret;

	ret = get_dev_by_port(port->de_port, UCLASS_DISPLAY, &port->di_dev);
	if (ret || !port->di_dev) {
		debug("Failed to find di udevice\n");
		return ret ? ret : -ENODEV;
	}

	port->di = dev_get_priv(port->di_dev);
	return 0;
}

static int aic_dss_find_panel(struct udevice *dev, int i)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	struct aic_dss_port *port = &priv->ports[i];
	ofnode node;
	int ret;

	node = aic_dss_get_port(port->di_dev, "port@1");
	if (ofnode_valid(node)) {
		ret = get_dev_by_port(node, UCLASS_PANEL, &port->panel_dev);
		if (!ret && port->panel_dev) {
			port->panel = dev_get_priv(port->panel_dev);
			return 0;
		}
	}

	if (port->di->get_panel)
		port->panel = port->di->get_panel(port->di);

	return port->panel ? 0 : -ENODEV;
}

static void aic_dss_video_mode_to_dt(struct udevice *dev, struct fb_videomode *vm)
{
	struct aicfb_dt *dt = dev_get_plat(dev);
	struct aicfb_format *f = dt->format;

	if (!dt->width)
		dt->width = vm->xres;

	if (!dt->height)
		dt->height = vm->yres;

	if (!dt->stride)
		dt->stride = ALIGN_8B(dt->width * f->bits_per_pixel / 8);
}

/* Point the shared engine and interface drivers at the given port */
static void aic_dss_select(struct aic_dss_priv *priv, int i)
{
	struct aic_dss_port *port = &priv->ports[i];

	if (priv->de->select_port)
		priv->de->select_port(port->port_id);

	if (port->di->select)
		port->di->select(port->di);
}

static void aic_dss_get_panel_info(struct aic_dss_priv *priv, int i,
		struct fb_videomode *vm)
{
	struct aic_dss_port *port = &priv->ports[i];

	aic_dss_select(priv, i);
	port->panel->funcs->get_video_mode(port->panel, vm);
	priv->de->set_mode(port->panel, vm);
	port->di->attach_panel(port->panel);
}

static void aic_dss_register_panel_callback(struct aic_dss_priv *priv, int i)
{
	struct aic_dss_port *port = &priv->ports[i];
	struct aic_panel *p = port->panel;
	struct aic_panel_callbacks cb;

	cb.di_enable = port->di->enable;
	cb.di_send_cmd = port->di->send_cmd;
	cb.di_set_videomode = port->di->set_videomode;
	cb.timing_enable = priv->de->timing_enable;
	p->funcs->register_callback(port->panel, &cb);
}

static int aic_dss_parse_dt(struct udevice *dev)
{
	struct aicfb_dt *dt = dev_get_plat(dev);
	const char *format;
	int i;

	if (dev_read_u32(dev, "width", &dt->width))
		dt->width = 0;

	if (dev_read_u32(dev, "height", &dt->height))
		dt->height = 0;

	if (dev_read_u32(dev, "stride", &dt->stride))
		dt->stride = 0;

	dt->format = &aic_dss_format_lists[0];
	format = dev_read_string(dev, "format");
	if (format) {
		for (i = 0; i < ARRAY_SIZE(aic_dss_format_lists); i++) {
			if (strcmp(format, aic_dss_format_lists[i].name))
				continue;
			dt->format = &aic_dss_format_lists[i];
			break;
		}
	}

	return 0;
}

static void aic_dss_enable_panel(struct udevice *dev, u32 on)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	int i;

	/* Turn off the display engine on exit, so that the OS starts from
	 * its reset state. */
	if (!on) {
		for (i = 0; i < priv->n_ports; i++) {
			struct aic_dss_port *port = &priv->ports[i];

			aic_dss_select(priv, i);
			if (port->di->clk_disable)
				port->di->clk_disable();
		}

		if (priv->de->clk_disable) {
			if (priv->de->select_port)
				priv->de->select_port(priv->ports[0].port_id);
			priv->de->clk_disable();
		}
		return;
	}

	/* The SPL falcon logo already enabled the panels. */
	if (aic_display_is_active())
		return;

	for (i = 0; i < priv->n_ports; i++) {
		struct aic_dss_port *port = &priv->ports[i];

		aic_dss_select(priv, i);
		port->panel->funcs->prepare(port->panel);
		port->panel->funcs->enable(port->panel);
	}
}

static void aic_dss_enable_clk(struct aic_dss_priv *priv, u32 on)
{
	ulong pixclk;
	int i;

	for (i = 0; i < priv->n_ports; i++) {
		struct aic_dss_port *port = &priv->ports[i];

		aic_dss_select(priv, i);
		priv->de->clk_enable();
		pixclk = priv->de->pixclk_rate();
		port->di->pixclk2mclk(pixclk);
		port->di->clk_enable();
		priv->de->pixclk_enable();
	}
}

/* Tmplement this weak function in the panel driver file */
__weak int panel_get_screen_id(struct aic_panel *p)
{
	return -1;
}

static void aic_dss_get_panel_id(struct udevice *dev, struct aic_dss_priv *priv)
{
	struct aicfb_dt *dt = dev_get_plat(dev);
	struct aicfb_format *f = dt->format;
	struct aic_dss_port *port = &priv->ports[0];

	if (panel_get_screen_id(port->panel) < 0)
		return;

	if (port->di->clk_disable)
		port->di->clk_disable();

	if (priv->de->clk_disable)
		priv->de->clk_disable();

	aic_delay_ms(1);
	/*
	 * overwrite the videomode and display interface parameters
	 * based on the panel ID read back from screen.
	 */
	aic_dss_get_panel_info(priv, 0, &priv->ports[0].vm);
	aic_dss_video_mode_to_dt(dev, &priv->ports[0].vm);

	dt->width = priv->ports[0].vm.xres;
	dt->height = priv->ports[0].vm.yres;
	dt->stride = ALIGN_8B(dt->width * f->bits_per_pixel / 8);

	aic_dss_enable_clk(priv, DSS_ON);
}

static void aic_dss_update_layer(struct udevice *dev)
{
	struct video_priv *uc_priv = dev_get_uclass_priv(dev);
	struct aic_dss_priv *priv = dev_get_priv(dev);
	struct aicfb_dt *dt = dev_get_plat(dev);
	struct aicfb_layer_data layer = {0};
	int i;

	layer.layer_id = AICFB_LAYER_TYPE_UI;
	layer.rect_id = 0;
	layer.enable = 1;
	layer.buf.phy_addr[0] = (uintptr_t)uc_priv->fb;
	layer.buf.stride[0] = dt->stride;
	layer.buf.format = dt->format->format;

	/* every port shows the same framebuffer */
	for (i = 0; i < priv->n_ports; i++) {
		u32 w = priv->ports[i].vm.xres;
		u32 h = priv->ports[i].vm.yres;

		layer.buf.size.width = min(w, dt->width);
		layer.buf.size.height = min(h, dt->height);
		layer.buf.crop_en = (dt->width > w || dt->height > h);
		layer.buf.crop.x = (dt->width > w) ? (dt->width - w) / 2 : 0;
		layer.buf.crop.y = (dt->height > h) ? (dt->height - h) / 2 : 0;
		layer.buf.crop.width = layer.buf.size.width;
		layer.buf.crop.height = layer.buf.size.height;

		if (priv->de->select_port)
			priv->de->select_port(priv->ports[i].port_id);
		priv->de->update_layer_config(&layer);
	}
}

static void aic_dss_video_init(struct udevice *dev)
{
	struct aicfb_dt *dt = dev_get_plat(dev);
	struct video_priv *uc_priv = dev_get_uclass_priv(dev);

	enum video_log2_bpp l2bpp;

	switch (dt->format->format) {
	case AIC_FMT_ARGB_8888:
		l2bpp = VIDEO_BPP32;
		break;
	case AIC_FMT_RGB_565:
		l2bpp = VIDEO_BPP16;
		break;
	default:
		l2bpp = VIDEO_BPP8;
	}

	uc_priv->xsize = dt->width;
	uc_priv->ysize = dt->height;
	uc_priv->line_length = dt->stride;
	uc_priv->bpix = l2bpp;

	video_set_flush_dcache(dev, true);
#ifdef CONFIG_SPL_BUILD
	struct aic_dss_priv *priv = dev_get_priv(dev);
	uc_priv->fb = (void *)priv->fb_start;
	uc_priv->fb_size = dt->stride * dt->height;
#ifdef CONFIG_SYS_WHITE_ON_BLACK
	memset(uc_priv->fb, 0x00, uc_priv->fb_size);
#else
	memset(uc_priv->fb, 0xFF, uc_priv->fb_size);
#endif
	flush_dcache_range(priv->fb_start, priv->fb_start + uc_priv->fb_size);
#endif
}

static int aic_dss_probe(struct udevice *dev)
{
	struct aic_dss_priv *priv = dev_get_priv(dev);
	struct video_uc_plat *plat = dev_get_uclass_plat(dev);
	int i;

#ifndef CONFIG_SPL_BUILD
	/* Before relocation we don't need to do anything */
	if (!(gd->flags & GD_FLG_RELOC))
		return 0;

	priv->fb_start = plat->base;
	debug("%s() fb_start: fb_base 0x%lx, size 0x%x\n",
	       __func__, plat->base, plat->size);
#else
	int parent, node, ret;
	struct fdt_resource reg_res;
	void *blob = (void *)(uintptr_t)board_get_dtb_ram_top(0);

	parent = fdt_path_offset(blob, "/reserved-memory");
	if (parent < 0) {
		pr_err("not find reserved-memory\n");
		return parent;
	}

	fdt_for_each_subnode(node, blob, parent) {
		const char *name = fdt_get_name(blob, node, NULL);

		if (strncmp(name, "aic-logo", 8) == 0) {
			ret = fdt_get_resource(blob, node, "reg", 0, &reg_res);

			priv->fb_start = reg_res.start;
			plat->base = reg_res.start;
			break;
		}
	}

	/* No logo buffer (falcon DTB not loaded): leave the display off */
	if (!priv->fb_start) {
		debug("%s: no aic-logo reserved memory\n", __func__);
		return -ENODEV;
	}
#endif

	/* Find the component devices, and turn on */
	if (aic_dss_enum_ports(dev))
		return -EINVAL;

	if (aic_dss_find_de(dev)) {
		dev_err(dev, "Failed to find display engine\n");
		return -EINVAL;
	}

	for (i = 0; i < priv->n_ports; i++) {
		if (aic_dss_find_di(dev, i)) {
			dev_err(dev, "Failed to find display interface %d\n", i);
			return -EINVAL;
		}

		if (aic_dss_find_panel(dev, i)) {
			dev_err(dev, "Failed to find panel %d\n", i);
			return -EINVAL;
		}
	}

	/* the first port defines the framebuffer geometry */
	for (i = 0; i < priv->n_ports; i++) {
		aic_dss_get_panel_info(priv, i, &priv->ports[i].vm);

		if (i == 0)
			aic_dss_video_mode_to_dt(dev, &priv->ports[i].vm);
	}

	for (i = 0; i < priv->n_ports; i++)
		aic_dss_register_panel_callback(priv, i);

	aic_dss_enable_clk(priv, DSS_ON);
	aic_dss_get_panel_id(dev, priv);
	aic_dss_video_init(dev);

	return 0;
}

static int aic_dss_ofdata_to_platdata(struct udevice *dev)
{
	int ret;

	ret = aic_dss_parse_dt(dev);
	if (ret) {
		debug("parse_dt failed %s(%s)\n", __func__, dev_read_name(dev));
		return ret;
	}
	return 0;
}

static int aic_dss_bind(struct udevice *dev)
{
	struct video_uc_plat *plat = dev_get_uclass_plat(dev);

	plat->size = CONFIG_VIDEO_ARTINCHIP_MAX_XRES *
		CONFIG_VIDEO_ARTINCHIP_MAX_YRES *
		(CONFIG_VIDEO_ARTINCHIP_MAX_BPP >> 3);

	return 0;
}

static struct aicfb_ops aic_dss_ops = {
	.update_layer = aic_dss_update_layer,
	.enable_panel = aic_dss_enable_panel,
};

static int aic_dss_video_sync(struct udevice *vid)
{
#if !CONFIG_IS_ENABLED(SYS_DCACHE_OFF)
	struct video_priv *priv = dev_get_uclass_priv(vid);

	if (priv->flush_dcache)
		flush_dcache_range((ulong)priv->fb,
				   ALIGN((ulong)priv->fb + priv->fb_size,
					 CONFIG_SYS_CACHELINE_SIZE));
#endif
	return 0;
}

static const struct video_ops aic_dss_video_ops = {
	.video_sync = aic_dss_video_sync,
};

static const struct udevice_id aic_dss_match_ids[] = {
	{ .compatible = "artinchip,display-subsystem",
	  .data = (ulong)&aic_dss_ops },
	{ /* sentinel */ }
};

U_BOOT_DRIVER(artinchip_dss) = {
	.name               = "artinchip_dss",
	.id                 = UCLASS_VIDEO,
	.of_match           = aic_dss_match_ids,
	.ops                = &aic_dss_video_ops,
	.bind               = aic_dss_bind,
	.probe              = aic_dss_probe,
	.flags              = DM_FLAG_PRE_RELOC,
	.of_to_plat         = aic_dss_ofdata_to_platdata,
	.priv_auto          = sizeof(struct aic_dss_priv),
	.plat_auto          = sizeof(struct aicfb_dt),
};
