// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/device.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/types.h>

#include <drm/drm_crtc.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include <drm/artinchip_mipi_dbi_host.h>

#define GC9108_CLOCK	2400

static struct artinchip_dbi_panel_config gc9108_config = {
	.dbi_mode = SPI,
	.dbi_format = SPI_4LINE_RGB565,
};

struct gc9108 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode gc9108_mode = {
	.hdisplay	= 128,
	.hsync_start	= 128 + 2,
	.hsync_end	= 128 + 2 + 2,
	.htotal		= 128 + 2 + 2 + 4,

	.vdisplay	= 128,
	.vsync_start	= 128 + 2,
	.vsync_end	= 128 + 2 + 2,
	.vtotal		= 128 + 2 + 2 + 4,
	.clock		= GC9108_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 28,
	.height_mm	= 35,
};

static inline struct gc9108 *panel_to_gc9108(struct drm_panel *panel)
{
	return container_of(panel, struct gc9108, panel);
}


static int gc9108_prepare(struct drm_panel *panel)
{
	struct gc9108 *ctx = panel_to_gc9108(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xFE);
	mipi_dbi_write_seq(dbi, 0xFE);
	mipi_dbi_write_seq(dbi, 0xEF);
	mipi_dbi_write_seq(dbi, 0xB3, 0x03);
	mipi_dbi_write_seq(dbi, 0xB6, 0x11);
	mipi_dbi_write_seq(dbi, 0xA3, 0x11);
	mipi_dbi_write_seq(dbi, 0x36, 0xD8);
	mipi_dbi_write_seq(dbi, 0x3A, 0x05);
	mipi_dbi_write_seq(dbi, 0xB4, 0x21);
	mipi_dbi_write_seq(dbi, 0xAC, 0x08);
	mipi_dbi_write_seq(dbi, 0xB1, 0xC0);
	mipi_dbi_write_seq(dbi, 0xE6, 0x50, 0x43);
	mipi_dbi_write_seq(dbi, 0xE7, 0x56, 0x43);
	mipi_dbi_write_seq(dbi, 0xF0, 0x1A, 0x60, 0x33, 0x6F, 0xFD, 0x3D, 0x30, 0x00,
			    0x00, 0x1F, 0x1F, 0x18, 0x1A, 0x0F);
	mipi_dbi_write_seq(dbi, 0xF1, 0x02, 0x27, 0x1B, 0x37, 0x59, 0x03, 0x30, 0x00,
			    0x00, 0x1F, 0x0F, 0x17, 0x1A, 0x0F);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x44, 0x00);
	mipi_dbi_write_seq(dbi, 0x11);
	mipi_dbi_write_seq(dbi, 0xFE);
	mipi_dbi_write_seq(dbi, 0xFF);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(120);
	mipi_dbi_write_seq(dbi, 0x29);
	mipi_dbi_write_seq(dbi, 0x2A, 0x00, 0x00, 0x00, 0x7F);
	mipi_dbi_write_seq(dbi, 0x2B, 0x00, 0x00, 0x00, 0x7F);
	mipi_dbi_write_seq(dbi, 0x2C);
	msleep(120);

	ctx->prepared = true;
	return 0;
}

static int gc9108_unprepare(struct drm_panel *panel)
{
	struct gc9108 *ctx = panel_to_gc9108(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int gc9108_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev, &gc9108_mode);

	if (!mode) {
		dev_err(panel->dev, "failed to duplicate display mode\n");
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	connector->display_info.width_mm = mode->width_mm;
	connector->display_info.height_mm = mode->height_mm;
	drm_mode_probed_add(connector, mode);

	return 1;
}

static const struct drm_panel_funcs gc9108_funcs = {
	.prepare = gc9108_prepare,
	.unprepare = gc9108_unprepare,
	.get_modes = gc9108_get_modes,
};

static int gc9108_probe(struct mipi_dbi_device *dbi)
{
	struct gc9108 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	dbi->format = MIPI_DBI_FMT_RGB565;
	drm_panel_init(&ctx->panel, &dbi->dev, &gc9108_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &gc9108_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void gc9108_remove(struct mipi_dbi_device *dbi)
{
	struct gc9108 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id gc9108_of_match[] = {
	{ .compatible = "panel-galaxycore-gc9108" }, { }
};
MODULE_DEVICE_TABLE(of, gc9108_of_match);

static struct mipi_dbi_driver gc9108_driver = {
	.driver = { .name = "panel-galaxycore-gc9108", .of_match_table = gc9108_of_match, },
	.probe = gc9108_probe,
	.remove = gc9108_remove,
};
module_mipi_dbi_driver(gc9108_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Galaxycore GC9108 panel driver");
MODULE_LICENSE("GPL");
