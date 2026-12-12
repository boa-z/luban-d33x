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

#define ILI9488_CLOCK	6000

static struct artinchip_dbi_panel_config ili9488_config = {
	.dbi_mode = I8080,
	.dbi_format = I8080_RGB666_16BIT_3CYCLE,
};

struct ili9488 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode ili9488_mode = {
	.hdisplay	= 320,
	.hsync_start	= 320 + 3,
	.hsync_end	= 320 + 3 + 1,
	.htotal		= 320 + 3 + 1 + 2,

	.vdisplay	= 480,
	.vsync_start	= 480 + 2,
	.vsync_end	= 480 + 2 + 1,
	.vtotal		= 480 + 2 + 1 + 3,

	.clock		= ILI9488_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 36,
	.height_mm	= 78,
};


static inline struct ili9488 *panel_to_ili9488(struct drm_panel *panel)
{
	return container_of(panel, struct ili9488, panel);
}

static int ili9488_prepare(struct drm_panel *panel)
{
	struct ili9488 *ctx = panel_to_ili9488(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xF7, 0xA9, 0x51, 0x2C, 0x82);
	mipi_dbi_write_seq(dbi, 0xEC, 0x00, 0x02, 0x03, 0x7A);
	mipi_dbi_write_seq(dbi, 0xC0, 0x13, 0x13);
	mipi_dbi_write_seq(dbi, 0xC1, 0x41);
	mipi_dbi_write_seq(dbi, 0xC5, 0x00, 0x28, 0x80);
	mipi_dbi_write_seq(dbi, 0xB1, 0xB0, 0x11);
	mipi_dbi_write_seq(dbi, 0xB4, 0x02);
	mipi_dbi_write_seq(dbi, 0xB6, 0x02, 0x22);
	mipi_dbi_write_seq(dbi, 0xB7, 0xC6);
	mipi_dbi_write_seq(dbi, 0xBE, 0x00, 0x04);
	mipi_dbi_write_seq(dbi, 0xE9, 0x00);
	mipi_dbi_write_seq(dbi, 0xB7, 0x07);
	mipi_dbi_write_seq(dbi, 0xF4, 0x00, 0x00, 0x0F);
	mipi_dbi_write_seq(dbi, 0xE0, 0x00, 0x04, 0x0E, 0x08, 0x17, 0x0A, 0x40, 0x79, 0x4D,
			    0x07, 0x0E, 0x0A, 0x1A, 0x1D, 0x0F);
	mipi_dbi_write_seq(dbi, 0xE1, 0x00, 0x1B, 0x1F, 0x02, 0x10, 0x05, 0x32, 0x34, 0x43,
			    0x02, 0x0A, 0x09, 0x33, 0x37, 0x0F);
	mipi_dbi_write_seq(dbi, 0xF4, 0x00, 0x00, 0x0F);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x44, 0x00, 0x10);
	mipi_dbi_write_seq(dbi, 0x33, 0x00, 0x00, 0x01, 0xE0, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0x37, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0x2A, 0x00, 0x00, 0x01, 0x3F);
	mipi_dbi_write_seq(dbi, 0x2B, 0x00, 0x00, 0x01, 0xDF);
	mipi_dbi_write_seq(dbi, 0x36, 0x08);
	mipi_dbi_write_seq(dbi, 0x3A, 0x66);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(120);
	mipi_dbi_write_seq(dbi, 0x29);
	mipi_dbi_write_seq(dbi, 0x50);

	ctx->prepared = true;
	return 0;
}

static int ili9488_unprepare(struct drm_panel *panel)
{
	struct ili9488 *ctx = panel_to_ili9488(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int ili9488_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ili9488_mode);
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

static const struct drm_panel_funcs ili9488_funcs = {
	.prepare = ili9488_prepare,
	.unprepare = ili9488_unprepare,
	.get_modes = ili9488_get_modes,
};

static int ili9488_probe(struct mipi_dbi_device *dbi)
{
	struct ili9488 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	dbi->format = MIPI_DBI_FMT_RGB666;

	drm_panel_init(&ctx->panel, &dbi->dev, &ili9488_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &ili9488_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void ili9488_remove(struct mipi_dbi_device *dbi)
{
	struct ili9488 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id ili9488_of_match[] = {
	{ .compatible = "panel-ilitek-ili9488" },
	{ }
};
MODULE_DEVICE_TABLE(of, ili9488_of_match);

static struct mipi_dbi_driver ili9488_driver = {
	.driver = {
		.name = "panel-ilitek-ili9488",
		.of_match_table = ili9488_of_match,
	},
	.probe = ili9488_probe,
	.remove = ili9488_remove,
};
module_mipi_dbi_driver(ili9488_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Ilitek ILI9488 panel driver");
MODULE_LICENSE("GPL");
