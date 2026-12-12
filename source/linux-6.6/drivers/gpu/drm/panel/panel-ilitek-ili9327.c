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

#define ILI9327_CLOCK	2900

static struct artinchip_dbi_panel_config ili9327_config = {
	.dbi_mode = SPI,
	.dbi_format = SPI_4LINE_RGB565,
};

struct ili9327 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode ili9327_mode = {
	.hdisplay	= 240,
	.hsync_start	= 240 + 3,
	.hsync_end	= 240 + 3 + 1,
	.htotal		= 240 + 3 + 1 + 2,

	.vdisplay	= 400,
	.vsync_start	= 400 + 2,
	.vsync_end	= 400 + 2 + 1,
	.vtotal		= 400 + 2 + 1 + 3,
	.clock		= ILI9327_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 38,
	.height_mm	= 63,
};


static inline struct ili9327 *panel_to_ili9327(struct drm_panel *panel)
{
	return container_of(panel, struct ili9327, panel);
}

static int ili9327_prepare(struct drm_panel *panel)
{
	struct ili9327 *ctx = panel_to_ili9327(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xE9, 0x20);
	mipi_dbi_write_seq(dbi, 0xEA, 0x00, 0xC0);
	mipi_dbi_write_seq(dbi, 0xE6, 0x0B, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0xD1, 0x00, 0x65, 0x1A);
	mipi_dbi_write_seq(dbi, 0xD0, 0x07, 0x01, 0x8B);
	mipi_dbi_write_seq(dbi, 0x36, 0x48);
	mipi_dbi_write_seq(dbi, 0x3A, 0x55);
	mipi_dbi_write_seq(dbi, 0xC1, 0x10, 0x10, 0x02, 0x02);
	mipi_dbi_write_seq(dbi, 0xC0, 0x00, 0x35, 0x00, 0x00, 0x01, 0x02);
	mipi_dbi_write_seq(dbi, 0xC5, 0x02);
	mipi_dbi_write_seq(dbi, 0x21);
	mipi_dbi_write_seq(dbi, 0xD2, 0x01, 0x22);
	mipi_dbi_write_seq(dbi, 0xC8, 0x00, 0x77, 0x77, 0x03, 0x07, 0x08, 0x00, 0x00, 0x77,
			    0x30, 0x00, 0x07, 0x08, 0x80, 0x00);
	mipi_dbi_write_seq(dbi, 0x2A, 0x00, 0x00, 0x00, 0xF0);
	mipi_dbi_write_seq(dbi, 0x2B, 0x00, 0x00, 0x01, 0x90);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(200);
	mipi_dbi_write_seq(dbi, 0x29);
	msleep(20);

	ctx->prepared = true;
	return 0;
}

static int ili9327_unprepare(struct drm_panel *panel)
{
	struct ili9327 *ctx = panel_to_ili9327(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int ili9327_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ili9327_mode);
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

static const struct drm_panel_funcs ili9327_funcs = {
	.prepare = ili9327_prepare,
	.unprepare = ili9327_unprepare,
	.get_modes = ili9327_get_modes,
};

static int ili9327_probe(struct mipi_dbi_device *dbi)
{
	struct ili9327 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	dbi->format = MIPI_DBI_FMT_RGB565;

	drm_panel_init(&ctx->panel, &dbi->dev, &ili9327_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &ili9327_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void ili9327_remove(struct mipi_dbi_device *dbi)
{
	struct ili9327 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id ili9327_of_match[] = {
	{ .compatible = "panel-ilitek-ili9327" },
	{ }
};
MODULE_DEVICE_TABLE(of, ili9327_of_match);

static struct mipi_dbi_driver ili9327_driver = {
	.driver = {
		.name = "panel-ilitek-ili9327",
		.of_match_table = ili9327_of_match,
	},
	.probe = ili9327_probe,
	.remove = ili9327_remove,
};
module_mipi_dbi_driver(ili9327_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Ilitek ILI9327 panel driver");
MODULE_LICENSE("GPL");
