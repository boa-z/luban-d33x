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

#define CO5300_CLOCK	6700

static struct artinchip_dbi_panel_config co5300_config = {
	.dbi_mode = SPI,
	.dbi_format = SPI_4SDA_RGB888,
	.first_line = 0x2c,
	.other_line = 0x3c,
};

static struct artinchip_dbi_spi_config co5300_spi = {
	.qspi_mode = 0,
	.vbp_num = 0,
	.code1_cfg = 0,
	.code = {0x02, 0x00, 0x00},
};

struct co5300 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode co5300_mode = {
	.hdisplay	= 800,
	.hsync_start	= 800 + 10,
	.hsync_end	= 800 + 10 + 10,
	.htotal		= 800 + 10 + 10 + 20,

	.vdisplay	= 480,
	.vsync_start	= 480 + 5,
	.vsync_end	= 480 + 5 + 5,
	.vtotal		= 480 + 5 + 5 + 10,
	.clock		= CO5300_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 108,
	.height_mm	= 64,
};

static inline struct co5300 *panel_to_co5300(struct drm_panel *panel)
{
	return container_of(panel, struct co5300, panel);
}

static int co5300_prepare(struct drm_panel *panel)
{
	struct co5300 *ctx = panel_to_co5300(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xFE, 0x00);
	mipi_dbi_write_seq(dbi, 0xC4, 0x80);
	mipi_dbi_write_seq(dbi, 0x3A, 0x77);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x53, 0x20);
	mipi_dbi_write_seq(dbi, 0x51, 0xFF);
	mipi_dbi_write_seq(dbi, 0x63, 0xFF);
	mipi_dbi_write_seq(dbi, 0x2A, 0x00, 0x00, 0x01, 0x0F);
	mipi_dbi_write_seq(dbi, 0x2B, 0x00, 0x00, 0x01, 0xD1);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(60);
	mipi_dbi_write_seq(dbi, 0x29);

	ctx->prepared = true;
	return 0;
}

static int co5300_unprepare(struct drm_panel *panel)
{
	struct co5300 *ctx = panel_to_co5300(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int co5300_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev, &co5300_mode);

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

static const struct drm_panel_funcs co5300_funcs = {
	.prepare = co5300_prepare,
	.unprepare = co5300_unprepare,
	.get_modes = co5300_get_modes,
};

static int co5300_probe(struct mipi_dbi_device *dbi)
{
	struct co5300 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);
	co5300_config.spi = &co5300_spi;
	dbi->format = MIPI_DBI_FMT_RGB565;
	drm_panel_init(&ctx->panel, &dbi->dev, &co5300_funcs, DRM_MODE_CONNECTOR_Unknown);
	dev_set_drvdata(&dbi->dev, &co5300_config);
	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "failed to attach to DBI host: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void co5300_remove(struct mipi_dbi_device *dbi)
{
	struct co5300 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id co5300_of_match[] = {
	{ .compatible = "panel-chipone-co5300" }, { }
};
MODULE_DEVICE_TABLE(of, co5300_of_match);

static struct mipi_dbi_driver co5300_driver = {
	.driver = { .name = "panel-chipone-co5300", .of_match_table = co5300_of_match, },
	.probe = co5300_probe,
	.remove = co5300_remove,
};
module_mipi_dbi_driver(co5300_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Chipone CO5300 panel driver");
MODULE_LICENSE("GPL");
