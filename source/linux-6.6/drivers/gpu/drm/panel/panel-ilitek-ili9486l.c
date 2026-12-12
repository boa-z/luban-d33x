// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */
#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/regulator/consumer.h>

#include <video/mipi_display.h>

#include <drm/drm_crtc.h>
#include <drm/drm_device.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include <drm/artinchip_mipi_dbi_host.h>

#define ILI9486L_CLOCK	9216

static struct artinchip_dbi_panel_config ili9486l_config = {
	.dbi_mode = I8080,
	.dbi_format = I8080_RGB666_8BIT,
};

struct ili9486l {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode ili9486l_mode = {
	.hdisplay	= 320,
	.hsync_start	= 320 + 2,
	.hsync_end	= 320 + 2 + 1,
	.htotal		= 320 + 3 + 2 + 1,
	.vdisplay	= 480,
	.vsync_start	= 480 + 3,
	.vsync_end	= 480 + 3 + 2,
	.vtotal		= 480 + 1 + 3 + 2,
	.clock		= ILI9486L_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 36,
	.height_mm	= 78,
};

static inline struct ili9486l *panel_to_ili9486l(struct drm_panel *panel)
{
	return container_of(panel, struct ili9486l, panel);
}

static int ili9486l_unprepare(struct drm_panel *panel)
{
	struct ili9486l *ctx = panel_to_ili9486l(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int ili9486l_prepare(struct drm_panel *panel)
{
	struct ili9486l *ctx = panel_to_ili9486l(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xF2, 0x18, 0xA3, 0x12, 0x02,
			0xB2, 0x12, 0xFF, 0x10, 0x00);
	mipi_dbi_write_seq(dbi, 0xF8, 0x21, 0x04);
	mipi_dbi_write_seq(dbi, 0xF9, 0x00, 0x08);
	mipi_dbi_write_seq(dbi, 0xF1, 0x36, 0x04, 0x00, 0x3C, 0x0F, 0x8F);
	mipi_dbi_write_seq(dbi, 0xC0, 0x19, 0x1A);
	mipi_dbi_write_seq(dbi, 0xC1, 0x44);
	mipi_dbi_write_seq(dbi, 0xC2, 0x11);
	mipi_dbi_write_seq(dbi, 0xC5, 0x00, 0x06);
	mipi_dbi_write_seq(dbi, 0xB1, 0x80, 0x11);
	mipi_dbi_write_seq(dbi, 0xB4, 0x02);
	mipi_dbi_write_seq(dbi, 0xB0, 0x00);
	mipi_dbi_write_seq(dbi, 0xB6, 0x00, 0x22, 0x3B);
	mipi_dbi_write_seq(dbi, 0xB7, 0x07);
	mipi_dbi_write_seq(dbi, 0xE0, 0x1F, 0x25, 0x22, 0x0A, 0x05, 0x07,
			0x50, 0xA8, 0x40, 0x0D, 0x19, 0x07, 0x00, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0xE1, 0x1F, 0x3F, 0x3F, 0x08, 0x06, 0x02,
			0x3F, 0x75, 0x2E, 0x08, 0x0B, 0x05, 0x1D, 0x1A, 0x00);
	mipi_dbi_write_seq(dbi, 0x35, 0x01);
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
	msleep(120);

	ctx->prepared = true;

	return 0;
}

static int ili9486l_get_modes(struct drm_panel *panel,
				  struct drm_connector *connector)
{
	struct ili9486l *ctx = panel_to_ili9486l(panel);
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &ili9486l_mode);
	if (!mode) {
		dev_err(ctx->dev, "failed to add mode %ux%u@%u\n",
			ili9486l_mode.hdisplay, ili9486l_mode.vdisplay,
		drm_mode_vrefresh(&ili9486l_mode));
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;

	connector->display_info.width_mm = mode->width_mm;
	connector->display_info.height_mm = mode->height_mm;

	drm_mode_probed_add(connector, mode);

	return 1; /* Number of modes */
}

static const struct drm_panel_funcs ili9486l_funcs = {
	.unprepare = ili9486l_unprepare,
	.prepare = ili9486l_prepare,
	.get_modes = ili9486l_get_modes,
};

static int ili9486l_probe(struct mipi_dbi_device *dbi)
{
	struct ili9486l *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);

	dbi->format = MIPI_DBI_FMT_RGB666;

	drm_panel_init(&ctx->panel, &dbi->dev, &ili9486l_funcs,
				DRM_MODE_CONNECTOR_Unknown);

	dev_set_drvdata(&dbi->dev, &ili9486l_config);

	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "mipi_dbi_attach failed: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void ili9486l_remove(struct mipi_dbi_device *dbi)
{
	struct ili9486l *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id ili9486l_of_match[] = {
	{
		.compatible = "panel-ilitek-ili9486l",
	},
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ili9486l_of_match);

static struct mipi_dbi_driver ili9486l_driver = {
	.driver = {
		.name = "panel-ilitek-ili9486l",
		.of_match_table = ili9486l_of_match,
	},
	.probe = ili9486l_probe,
	.remove = ili9486l_remove,
};
module_mipi_dbi_driver(ili9486l_driver);
