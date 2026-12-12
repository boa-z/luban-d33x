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

#define ST77912_CLOCK	2500

static struct artinchip_dbi_panel_config st77912_config = {
	.dbi_mode = SPI,
	.dbi_format = SPI_4LINE_RGB565,
};

struct st77912 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode st77912_mode = {
	.hdisplay	= 240,
	.hsync_start	= 240 + 6,
	.hsync_end	= 240 + 6 + 6,
	.htotal		= 240 + 6 + 6 + 6,

	.vdisplay	= 240,
	.vsync_start	= 240 + 2,
	.vsync_end	= 240 + 2 + 2,
	.vtotal		= 240 + 2 + 2 + 2,
	.clock		= ST77912_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 32,
	.height_mm	= 32,
};


static inline struct st77912 *panel_to_st77912(struct drm_panel *panel)
{
	return container_of(panel, struct st77912, panel);
}

static int st77912_prepare(struct drm_panel *panel)
{
	struct st77912 *ctx = panel_to_st77912(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xF0, 0x01);
	mipi_dbi_write_seq(dbi, 0xF1, 0x01);
	mipi_dbi_write_seq(dbi, 0x7A, 0x83);
	mipi_dbi_write_seq(dbi, 0xB0, 0x5E);
	mipi_dbi_write_seq(dbi, 0xB1, 0x55);
	mipi_dbi_write_seq(dbi, 0xB2, 0x24);
	mipi_dbi_write_seq(dbi, 0xB4, 0xA7);
	mipi_dbi_write_seq(dbi, 0xB5, 0x54);
	mipi_dbi_write_seq(dbi, 0xB6, 0x8B);
	mipi_dbi_write_seq(dbi, 0xB7, 0x50);
	mipi_dbi_write_seq(dbi, 0xBA, 0x00);
	mipi_dbi_write_seq(dbi, 0xBB, 0x08);
	mipi_dbi_write_seq(dbi, 0xBC, 0x08);
	mipi_dbi_write_seq(dbi, 0xBD, 0x00);
	mipi_dbi_write_seq(dbi, 0xC0, 0x80);
	mipi_dbi_write_seq(dbi, 0xC1, 0x08);
	mipi_dbi_write_seq(dbi, 0xC2, 0x54);
	mipi_dbi_write_seq(dbi, 0xC3, 0x80);
	mipi_dbi_write_seq(dbi, 0xC4, 0x08);
	mipi_dbi_write_seq(dbi, 0xC5, 0x54);
	mipi_dbi_write_seq(dbi, 0xC6, 0xA9);
	mipi_dbi_write_seq(dbi, 0xC7, 0x41);
	mipi_dbi_write_seq(dbi, 0xC8, 0x51);
	mipi_dbi_write_seq(dbi, 0xC9, 0xA9);
	mipi_dbi_write_seq(dbi, 0xCA, 0x41);
	mipi_dbi_write_seq(dbi, 0xCB, 0x51);
	mipi_dbi_write_seq(dbi, 0xD0, 0x80);
	mipi_dbi_write_seq(dbi, 0xD1, 0xF0);
	mipi_dbi_write_seq(dbi, 0xD2, 0xF0);
	mipi_dbi_write_seq(dbi, 0xF5, 0x00, 0xA5);
	mipi_dbi_write_seq(dbi, 0xDD, 0x36);
	mipi_dbi_write_seq(dbi, 0xDE, 0x36);
	mipi_dbi_write_seq(dbi, 0xF0, 0x02);
	mipi_dbi_write_seq(dbi, 0xF1, 0x01);
	mipi_dbi_write_seq(dbi, 0xE0, 0xF0, 0x16, 0x1C, 0x0A, 0x0A, 0x06, 0x3E, 0x33,
			    0x53, 0x07, 0x14, 0x13, 0x31, 0x35);
	mipi_dbi_write_seq(dbi, 0xE1, 0xF0, 0x16, 0x1C, 0x0A, 0x0A, 0x06, 0x3E, 0x33,
			    0x53, 0x07, 0x14, 0x13, 0x31, 0x35);
	mipi_dbi_write_seq(dbi, 0xF0, 0x10);
	mipi_dbi_write_seq(dbi, 0xF3, 0x10);
	mipi_dbi_write_seq(dbi, 0xE0, 0x0B);
	mipi_dbi_write_seq(dbi, 0xE1, 0x00);
	mipi_dbi_write_seq(dbi, 0xE2, 0x00);
	mipi_dbi_write_seq(dbi, 0xE3, 0x00);
	mipi_dbi_write_seq(dbi, 0xE4, 0xE0);
	mipi_dbi_write_seq(dbi, 0xE5, 0x06);
	mipi_dbi_write_seq(dbi, 0xE6, 0x21);
	mipi_dbi_write_seq(dbi, 0xE7, 0x80);
	mipi_dbi_write_seq(dbi, 0xE8, 0x0A);
	mipi_dbi_write_seq(dbi, 0xE9, 0x00);
	mipi_dbi_write_seq(dbi, 0xEA, 0x04);
	mipi_dbi_write_seq(dbi, 0xEB, 0x00);
	mipi_dbi_write_seq(dbi, 0xEC, 0x00);
	mipi_dbi_write_seq(dbi, 0xED, 0x24);
	mipi_dbi_write_seq(dbi, 0xEE, 0x00);
	mipi_dbi_write_seq(dbi, 0xEF, 0x00);
	mipi_dbi_write_seq(dbi, 0xF8, 0xFF);
	mipi_dbi_write_seq(dbi, 0xF9, 0x00);
	mipi_dbi_write_seq(dbi, 0xFA, 0x00);
	mipi_dbi_write_seq(dbi, 0xFB, 0x30);
	mipi_dbi_write_seq(dbi, 0xFC, 0x00);
	mipi_dbi_write_seq(dbi, 0xFD, 0x00);
	mipi_dbi_write_seq(dbi, 0xFE, 0x00);
	mipi_dbi_write_seq(dbi, 0xFF, 0x00);
	mipi_dbi_write_seq(dbi, 0x60, 0x40);
	mipi_dbi_write_seq(dbi, 0x61, 0x08);
	mipi_dbi_write_seq(dbi, 0x62, 0x00);
	mipi_dbi_write_seq(dbi, 0x63, 0x41);
	mipi_dbi_write_seq(dbi, 0x64, 0xED);
	mipi_dbi_write_seq(dbi, 0x65, 0x00);
	mipi_dbi_write_seq(dbi, 0x66, 0x40);
	mipi_dbi_write_seq(dbi, 0x67, 0x00);
	mipi_dbi_write_seq(dbi, 0x68, 0x00);
	mipi_dbi_write_seq(dbi, 0x69, 0x40);
	mipi_dbi_write_seq(dbi, 0x6A, 0x00);
	mipi_dbi_write_seq(dbi, 0x6B, 0x00);
	mipi_dbi_write_seq(dbi, 0x70, 0x40);
	mipi_dbi_write_seq(dbi, 0x71, 0x07);
	mipi_dbi_write_seq(dbi, 0x72, 0x00);
	mipi_dbi_write_seq(dbi, 0x73, 0x41);
	mipi_dbi_write_seq(dbi, 0x74, 0xEC);
	mipi_dbi_write_seq(dbi, 0x75, 0x00);
	mipi_dbi_write_seq(dbi, 0x76, 0x40);
	mipi_dbi_write_seq(dbi, 0x77, 0x00);
	mipi_dbi_write_seq(dbi, 0x78, 0x00);
	mipi_dbi_write_seq(dbi, 0x79, 0x40);
	mipi_dbi_write_seq(dbi, 0x7A, 0x00);
	mipi_dbi_write_seq(dbi, 0x7B, 0x00);
	mipi_dbi_write_seq(dbi, 0x80, 0x48);
	mipi_dbi_write_seq(dbi, 0x81, 0x00);
	mipi_dbi_write_seq(dbi, 0x82, 0x0A);
	mipi_dbi_write_seq(dbi, 0x83, 0x01);
	mipi_dbi_write_seq(dbi, 0x84, 0xEA);
	mipi_dbi_write_seq(dbi, 0x85, 0x00);
	mipi_dbi_write_seq(dbi, 0x86, 0x00);
	mipi_dbi_write_seq(dbi, 0x87, 0x00);
	mipi_dbi_write_seq(dbi, 0x88, 0x48);
	mipi_dbi_write_seq(dbi, 0x89, 0x00);
	mipi_dbi_write_seq(dbi, 0x8A, 0x0C);
	mipi_dbi_write_seq(dbi, 0x8B, 0x01);
	mipi_dbi_write_seq(dbi, 0x8C, 0xEC);
	mipi_dbi_write_seq(dbi, 0x8D, 0x00);
	mipi_dbi_write_seq(dbi, 0x8E, 0x00);
	mipi_dbi_write_seq(dbi, 0x8F, 0x00);
	mipi_dbi_write_seq(dbi, 0x90, 0x48);
	mipi_dbi_write_seq(dbi, 0x91, 0x00);
	mipi_dbi_write_seq(dbi, 0x92, 0x0E);
	mipi_dbi_write_seq(dbi, 0x93, 0x01);
	mipi_dbi_write_seq(dbi, 0x94, 0xEE);
	mipi_dbi_write_seq(dbi, 0x95, 0x00);
	mipi_dbi_write_seq(dbi, 0x96, 0x00);
	mipi_dbi_write_seq(dbi, 0x97, 0x00);
	mipi_dbi_write_seq(dbi, 0x98, 0x48);
	mipi_dbi_write_seq(dbi, 0x99, 0x00);
	mipi_dbi_write_seq(dbi, 0x9A, 0x10);
	mipi_dbi_write_seq(dbi, 0x9B, 0x01);
	mipi_dbi_write_seq(dbi, 0x9C, 0xF0);
	mipi_dbi_write_seq(dbi, 0x9D, 0x00);
	mipi_dbi_write_seq(dbi, 0x9E, 0x00);
	mipi_dbi_write_seq(dbi, 0x9F, 0x00);
	mipi_dbi_write_seq(dbi, 0xA0, 0x48);
	mipi_dbi_write_seq(dbi, 0xA1, 0x00);
	mipi_dbi_write_seq(dbi, 0xA2, 0x09);
	mipi_dbi_write_seq(dbi, 0xA3, 0x01);
	mipi_dbi_write_seq(dbi, 0xA4, 0xE9);
	mipi_dbi_write_seq(dbi, 0xA5, 0x00);
	mipi_dbi_write_seq(dbi, 0xA6, 0x00);
	mipi_dbi_write_seq(dbi, 0xA7, 0x00);
	mipi_dbi_write_seq(dbi, 0xA8, 0x48);
	mipi_dbi_write_seq(dbi, 0xA9, 0x00);
	mipi_dbi_write_seq(dbi, 0xAA, 0x0B);
	mipi_dbi_write_seq(dbi, 0xAB, 0x01);
	mipi_dbi_write_seq(dbi, 0xAC, 0xEB);
	mipi_dbi_write_seq(dbi, 0xAD, 0x00);
	mipi_dbi_write_seq(dbi, 0xAE, 0x00);
	mipi_dbi_write_seq(dbi, 0xAF, 0x00);
	mipi_dbi_write_seq(dbi, 0xB0, 0x48);
	mipi_dbi_write_seq(dbi, 0xB1, 0x00);
	mipi_dbi_write_seq(dbi, 0xB2, 0x0D);
	mipi_dbi_write_seq(dbi, 0xB3, 0x01);
	mipi_dbi_write_seq(dbi, 0xB4, 0xED);
	mipi_dbi_write_seq(dbi, 0xB5, 0x00);
	mipi_dbi_write_seq(dbi, 0xB6, 0x00);
	mipi_dbi_write_seq(dbi, 0xB7, 0x00);
	mipi_dbi_write_seq(dbi, 0xB8, 0x48);
	mipi_dbi_write_seq(dbi, 0xB9, 0x00);
	mipi_dbi_write_seq(dbi, 0xBA, 0x0F);
	mipi_dbi_write_seq(dbi, 0xBB, 0x01);
	mipi_dbi_write_seq(dbi, 0xBC, 0xEF);
	mipi_dbi_write_seq(dbi, 0xBD, 0x00);
	mipi_dbi_write_seq(dbi, 0xBE, 0x00);
	mipi_dbi_write_seq(dbi, 0xBF, 0x00);
	mipi_dbi_write_seq(dbi, 0xC0, 0x88);
	mipi_dbi_write_seq(dbi, 0xC1, 0x99);
	mipi_dbi_write_seq(dbi, 0xC2, 0x01);
	mipi_dbi_write_seq(dbi, 0xC3, 0xAA);
	mipi_dbi_write_seq(dbi, 0xC4, 0xBB);
	mipi_dbi_write_seq(dbi, 0xC5, 0x74);
	mipi_dbi_write_seq(dbi, 0xC6, 0x65);
	mipi_dbi_write_seq(dbi, 0xC7, 0x56);
	mipi_dbi_write_seq(dbi, 0xC8, 0x47);
	mipi_dbi_write_seq(dbi, 0xC9, 0x10);
	mipi_dbi_write_seq(dbi, 0xD0, 0x88);
	mipi_dbi_write_seq(dbi, 0xD1, 0x99);
	mipi_dbi_write_seq(dbi, 0xD2, 0x01);
	mipi_dbi_write_seq(dbi, 0xD3, 0xAA);
	mipi_dbi_write_seq(dbi, 0xD4, 0xBB);
	mipi_dbi_write_seq(dbi, 0xD5, 0x74);
	mipi_dbi_write_seq(dbi, 0xD6, 0x65);
	mipi_dbi_write_seq(dbi, 0xD7, 0x56);
	mipi_dbi_write_seq(dbi, 0xD8, 0x47);
	mipi_dbi_write_seq(dbi, 0xD9, 0x10);
	mipi_dbi_write_seq(dbi, 0xF0, 0x08);
	mipi_dbi_write_seq(dbi, 0xF2, 0x08);
	mipi_dbi_write_seq(dbi, 0x71, 0x03);
	mipi_dbi_write_seq(dbi, 0x73, 0x30);
	mipi_dbi_write_seq(dbi, 0x76, 0x00);
	mipi_dbi_write_seq(dbi, 0x78, 0x33);
	mipi_dbi_write_seq(dbi, 0x79, 0x01);
	mipi_dbi_write_seq(dbi, 0x7B, 0xFA);
	mipi_dbi_write_seq(dbi, 0x7E, 0x16);
	mipi_dbi_write_seq(dbi, 0x86, 0x55);
	mipi_dbi_write_seq(dbi, 0x89, 0x61);
	mipi_dbi_write_seq(dbi, 0x8A, 0x00);
	mipi_dbi_write_seq(dbi, 0xF0, 0x01);
	mipi_dbi_write_seq(dbi, 0xF1, 0x01);
	mipi_dbi_write_seq(dbi, 0xA0, 0x0B);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2A);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2B);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2C);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2D);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2E);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x2F);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x30);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x31);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x32);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA3, 0x33);
	mipi_dbi_write_seq(dbi, 0xA5, 0xC3);
	msleep(1);
	mipi_dbi_write_seq(dbi, 0xA0, 0x09);
	mipi_dbi_write_seq(dbi, 0xF0, 0x00);
	mipi_dbi_write_seq(dbi, 0xF1, 0x10);
	mipi_dbi_write_seq(dbi, 0xF2, 0x84);
	mipi_dbi_write_seq(dbi, 0xF3, 0x01);
	mipi_dbi_write_seq(dbi, 0x3A, 0x05);
	mipi_dbi_write_seq(dbi, 0x21);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(120);
	mipi_dbi_write_seq(dbi, 0x29);

	ctx->prepared = true;
	return 0;
}

static int st77912_unprepare(struct drm_panel *panel)
{
	struct st77912 *ctx = panel_to_st77912(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int st77912_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev, &st77912_mode);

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

static const struct drm_panel_funcs st77912_funcs = {
	.prepare = st77912_prepare,
	.unprepare = st77912_unprepare,
	.get_modes = st77912_get_modes,
};

static int st77912_probe(struct mipi_dbi_device *dbi)
{
	struct st77912 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	dbi->format = MIPI_DBI_FMT_RGB565;
	drm_panel_init(&ctx->panel, &dbi->dev, &st77912_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &st77912_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void st77912_remove(struct mipi_dbi_device *dbi)
{
	struct st77912 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id st77912_of_match[] = {
	{ .compatible = "panel-sitronix-st77912" },
	{ }
};
MODULE_DEVICE_TABLE(of, st77912_of_match);

static struct mipi_dbi_driver st77912_driver = {
	.driver = {
		.name = "panel-sitronix-st77912",
		.of_match_table = st77912_of_match,
	},
	.probe = st77912_probe,
	.remove = st77912_remove,
};
module_mipi_dbi_driver(st77912_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Sitronix ST77912 panel driver");
MODULE_LICENSE("GPL");
