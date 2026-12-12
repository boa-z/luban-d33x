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

#define GC9B72NA_CLOCK	3400

static struct artinchip_dbi_panel_config gc9b72na_config = {
	.dbi_mode = I8080,
	.dbi_format = I8080_RGB565_8BIT,
};

struct gc9b72na {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode gc9b72na_mode = {
	.hdisplay	= 360,
	.hsync_start	= 360 + 2,
	.hsync_end	= 360 + 2 + 2,
	.htotal		= 360 + 2 + 2 + 2,

	.vdisplay	= 360,
	.vsync_start	= 360 + 2,
	.vsync_end	= 360 + 2 + 2,
	.vtotal		= 360 + 2 + 2 + 2,
	.clock		= GC9B72NA_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 33,
	.height_mm	= 33,
};

static inline struct gc9b72na *panel_to_gc9b72na(struct drm_panel *panel)
{
	return container_of(panel, struct gc9b72na, panel);
}


static int gc9b72na_prepare(struct drm_panel *panel)
{
	struct gc9b72na *ctx = panel_to_gc9b72na(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xFE);
	mipi_dbi_write_seq(dbi, 0xEF);
	mipi_dbi_write_seq(dbi, 0x80, 0x19);
	mipi_dbi_write_seq(dbi, 0x82, 0x09);
	mipi_dbi_write_seq(dbi, 0x83, 0x03);
	mipi_dbi_write_seq(dbi, 0x88, 0x00);
	mipi_dbi_write_seq(dbi, 0x89, 0x38);
	mipi_dbi_write_seq(dbi, 0x8A, 0x40);
	mipi_dbi_write_seq(dbi, 0x8B, 0x0A);
	mipi_dbi_write_seq(dbi, 0x8C, 0x00);
	mipi_dbi_write_seq(dbi, 0x81, 0xFF);
	mipi_dbi_write_seq(dbi, 0x84, 0xFF);
	mipi_dbi_write_seq(dbi, 0x85, 0xFF);
	mipi_dbi_write_seq(dbi, 0x86, 0xFF);
	mipi_dbi_write_seq(dbi, 0x87, 0xFF);
	mipi_dbi_write_seq(dbi, 0x8E, 0xFF);
	mipi_dbi_write_seq(dbi, 0x8F, 0xFF);
	mipi_dbi_write_seq(dbi, 0x98, 0x3E);
	mipi_dbi_write_seq(dbi, 0x99, 0x3E);
	mipi_dbi_write_seq(dbi, 0x7D, 0x72);
	mipi_dbi_write_seq(dbi, 0x70, 0x02, 0x03, 0x03, 0x06, 0x03, 0x03,
			    0x09, 0x07, 0x09, 0x03);
	mipi_dbi_write_seq(dbi, 0x90, 0x06, 0x06, 0x01, 0x01);
	mipi_dbi_write_seq(dbi, 0x93, 0x02, 0xFF, 0x00);
	mipi_dbi_write_seq(dbi, 0xCB, 0x02);
	mipi_dbi_write_seq(dbi, 0xFB, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0xF6, 0x00);
	mipi_dbi_write_seq(dbi, 0x6C, 0x00, 0x00, 0x22, 0x00, 0xCC, 0x04, 0x58);
	mipi_dbi_write_seq(dbi, 0xAA, 0x0B, 0x00);
	mipi_dbi_write_seq(dbi, 0xEC, 0x07);
	mipi_dbi_write_seq(dbi, 0xF9, 0x40);
	mipi_dbi_write_seq(dbi, 0xEB, 0x01, 0x67);
	mipi_dbi_write_seq(dbi, 0x74, 0x01, 0x60, 0x00, 0x00, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0xB5, 0x14, 0x14, 0x14);
	mipi_dbi_write_seq(dbi, 0x6E, 0x0B, 0x0B, 0x09, 0x09, 0x13, 0x13, 0x11, 0x11,
			    0x16, 0x15, 0x01, 0x04, 0x00, 0x0D, 0x1D, 0x00, 0x00, 0x1D,
			    0x0D, 0x00, 0x04, 0x08, 0x15, 0x16, 0x12, 0x12, 0x14, 0x14,
			    0x0A, 0x0A, 0x0C, 0x0C);
	mipi_dbi_write_seq(dbi, 0x60, 0x38, 0x1C, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x61, 0xF8, 0x0A, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x62, 0xF8, 0x0B, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x63, 0x38, 0x1C, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x64, 0x38, 0x20, 0x72, 0xF8, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x65, 0x78, 0x1A, 0x70, 0x0B, 0x56, 0x13);
	mipi_dbi_write_seq(dbi, 0x66, 0x38, 0x24, 0x72, 0xFC, 0x13, 0x56);
	mipi_dbi_write_seq(dbi, 0x68, 0xB3, 0x08, 0x0E, 0x08, 0x0E, 0x0A, 0x0A);
	mipi_dbi_write_seq(dbi, 0x69, 0xB3, 0x08, 0x0E, 0x08, 0x0E, 0x0A, 0x0A);
	mipi_dbi_write_seq(dbi, 0x6A, 0x00, 0x00);
	mipi_dbi_write_seq(dbi, 0x3A, 0x0D);
	mipi_dbi_write_seq(dbi, 0x36, 0x00);
	mipi_dbi_write_seq(dbi, 0x7C, 0xB6, 0x29);
	mipi_dbi_write_seq(dbi, 0xAC, 0x40);
	mipi_dbi_write_seq(dbi, 0xC3, 0x1A);
	mipi_dbi_write_seq(dbi, 0xC4, 0x24);
	mipi_dbi_write_seq(dbi, 0xC9, 0x2F);
	mipi_dbi_write_seq(dbi, 0xF0, 0x11, 0x17, 0x08, 0x06, 0x05, 0x38);
	mipi_dbi_write_seq(dbi, 0xF1, 0x4D, 0x72, 0x72, 0x2D, 0x34, 0x8F);
	mipi_dbi_write_seq(dbi, 0xF2, 0x11, 0x17, 0x08, 0x06, 0x05, 0x38);
	mipi_dbi_write_seq(dbi, 0xF3, 0x4D, 0x72, 0x72, 0x2D, 0x34, 0x8F);
	mipi_dbi_write_seq(dbi, 0xB4, 0x0A);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x3A, 0x05);
	mipi_dbi_write_seq(dbi, 0x2A, 0x00, 0x00, 0x01, 0x67);
	mipi_dbi_write_seq(dbi, 0x2B, 0x00, 0x00, 0x01, 0x67);
	mipi_dbi_write_seq(dbi, 0x2C);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(120);
	mipi_dbi_write_seq(dbi, 0x29);
	msleep(120);

	ctx->prepared = true;
	return 0;
}

static int gc9b72na_unprepare(struct drm_panel *panel)
{
	struct gc9b72na *ctx = panel_to_gc9b72na(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int gc9b72na_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev, &gc9b72na_mode);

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

static const struct drm_panel_funcs gc9b72na_funcs = {
	.prepare = gc9b72na_prepare,
	.unprepare = gc9b72na_unprepare,
	.get_modes = gc9b72na_get_modes,
};

static int gc9b72na_probe(struct mipi_dbi_device *dbi)
{
	struct gc9b72na *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	dbi->format = MIPI_DBI_FMT_RGB565;
	drm_panel_init(&ctx->panel, &dbi->dev, &gc9b72na_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &gc9b72na_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void gc9b72na_remove(struct mipi_dbi_device *dbi)
{
	struct gc9b72na *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id gc9b72na_of_match[] = {
	{ .compatible = "panel-galaxycore-gc9b72na" }, { }
};
MODULE_DEVICE_TABLE(of, gc9b72na_of_match);

static struct mipi_dbi_driver gc9b72na_driver = {
	.driver = { .name = "panel-galaxycore-gc9b72na", .of_match_table = gc9b72na_of_match, },
	.probe = gc9b72na_probe,
	.remove = gc9b72na_remove,
};
module_mipi_dbi_driver(gc9b72na_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Galaxycore GC9B72NA panel driver");
MODULE_LICENSE("GPL");
