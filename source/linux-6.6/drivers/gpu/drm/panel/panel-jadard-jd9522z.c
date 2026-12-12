// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/types.h>

#include <video/mipi_display.h>

#include <drm/drm_crtc.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

struct jd9522z {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static inline struct jd9522z *panel_to_jd9522z(struct drm_panel *panel)
{
	return container_of(panel, struct jd9522z, panel);
}

static const struct drm_display_mode jd9522z_mode = {
	.clock		= 140000,

	.hdisplay	= 1080,
	.hsync_start	= 1080 + 80,
	.hsync_end	= 1080 + 80 + 20,
	.htotal		= 1080 + 80 + 20 + 20,

	.vdisplay	= 1920,
	.vsync_start	= 1920 + 8,
	.vsync_end	= 1920 + 8 + 2,
	.vtotal		= 1920 + 8 + 2 + 6,

	.width_mm	= 68,
	.height_mm	= 121,
};

static int jd9522z_init(struct jd9522z *ctx)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	mipi_dsi_dcs_write_seq(dsi, 0xdf, 0x95, 0x22, 0xb7);
	mipi_dsi_dcs_write_seq(dsi, 0xb0, 0x01, 0x23, 0x06, 0x88, 0x65, 0x06, 0x00);
	mipi_dsi_dcs_write_seq(dsi, 0xb2, 0x01, 0x1d);
	mipi_dsi_dcs_write_seq(dsi, 0xb3, 0x01, 0x1d);
	mipi_dsi_dcs_write_seq(dsi, 0xb7, 0x00, 0xe0, 0x00, 0x00, 0xe0, 0x00);
	mipi_dsi_dcs_write_seq(dsi, 0xcf, 0x49, 0x24, 0x3f);
	mipi_dsi_dcs_write_seq(dsi, 0xb9, 0x22, 0xfc, 0x33, 0x00);
	mipi_dsi_dcs_write_seq(dsi, 0xc0, 0x04, 0x04);
	mipi_dsi_dcs_write_seq(dsi, 0xc1, 0x00, 0x10, 0x00);
	mipi_dsi_dcs_write_seq(dsi, 0xc3, 0x3c, 0x01, 0x01, 0x01, 0x01, 0x09,
			       0x1d, 0x20, 0x34, 0x37, 0x4b, 0x08, 0x03, 0x03,
			       0x03, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x4f);
	mipi_dsi_dcs_write_seq(dsi, 0xc4, 0x36, 0xc0, 0x56, 0x08, 0x07);
	mipi_dsi_dcs_write_seq(dsi, 0xbb, 0x01, 0x01, 0x24, 0x6a, 0x0a, 0x46,
			       0x14, 0x05);
	mipi_dsi_dcs_write_seq(dsi, 0xc8, 0x00, 0xff, 0xf9, 0xf5, 0xe9, 0xdf,
			       0xce, 0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92,
			       0x83, 0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26,
			       0x20, 0x1e, 0xff, 0xf9, 0xf5, 0xe9, 0xdf, 0xce,
			       0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92, 0x83,
			       0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26, 0x20,
			       0x1e);
	mipi_dsi_dcs_write_seq(dsi, 0xc9, 0x00, 0xff, 0xf9, 0xf5, 0xe9, 0xdf,
			       0xce, 0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92,
			       0x83, 0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26,
			       0x20, 0x1e, 0xff, 0xf9, 0xf5, 0xe9, 0xdf, 0xce,
			       0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92, 0x83,
			       0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26, 0x20,
			       0x1e);
	mipi_dsi_dcs_write_seq(dsi, 0xca, 0x00, 0xff, 0xf9, 0xf5, 0xe9, 0xdf,
			       0xce, 0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92,
			       0x83, 0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26,
			       0x20, 0x1e, 0xff, 0xf9, 0xf5, 0xe9, 0xdf, 0xce,
			       0xd7, 0xc2, 0xba, 0x9b, 0xa7, 0x9d, 0x92, 0x83,
			       0x65, 0x78, 0x64, 0x5b, 0x4a, 0x34, 0x26, 0x20,
			       0x1e);
	mipi_dsi_dcs_write_seq(dsi, 0xd0, 0x00, 0x1f, 0x1e, 0x1f, 0x01, 0x05,
			       0x0b, 0x09, 0x07, 0x1f, 0x1f, 0x1f, 0x21, 0x22,
			       0x23, 0x1f, 0x1f, 0x38, 0x00, 0x38, 0x01);
	mipi_dsi_dcs_write_seq(dsi, 0xd1, 0x00, 0x1f, 0x1e, 0x1f, 0x00, 0x04,
			       0x0a, 0x08, 0x06, 0x1f, 0x1f, 0x1f, 0x21, 0x22,
			       0x23, 0x1f, 0x1f, 0x38, 0x00, 0x38, 0x01);
	mipi_dsi_dcs_write_seq(dsi, 0xd2, 0x00, 0x1f, 0x1e, 0x1f, 0x00, 0x06,
			       0x08, 0x0a, 0x04, 0x1f, 0x1f, 0x1f, 0x21, 0x22,
			       0x23, 0x1f, 0x1f, 0x38, 0x00, 0x38, 0x01);
	mipi_dsi_dcs_write_seq(dsi, 0xd3, 0x00, 0x1f, 0x1e, 0x1f, 0x01, 0x07,
			       0x09, 0x0b, 0x05, 0x1f, 0x1f, 0x1f, 0x21, 0x22,
			       0x23, 0x1f, 0x1f, 0x38, 0x00, 0x38, 0x01);
	mipi_dsi_dcs_write_seq(dsi, 0xd4, 0x01, 0x07, 0x80, 0x15, 0x05, 0x00,
			       0x01, 0x02, 0x04, 0x50, 0x37, 0x87, 0x30, 0x01,
			       0x02, 0x01, 0x49, 0x70, 0x06, 0x04, 0x4f, 0x06,
			       0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x06,
			       0x02, 0x02);
	mipi_dsi_dcs_write_seq(dsi, 0xd5, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			       0x00, 0x80, 0x00, 0x00, 0x01, 0x49, 0x00, 0x07,
			       0x50, 0x00, 0x77, 0x99, 0x00, 0x49, 0xa0, 0x1f,
			       0x00, 0x00, 0x00, 0x06, 0x03, 0xc0, 0x00, 0x02,
			       0x06, 0x08, 0x08);
	mipi_dsi_dcs_write_seq(dsi, 0xbe, 0x5a, 0x62);
	mipi_dsi_dcs_write_seq(dsi, 0xdd, 0x2a, 0xa3, 0x2a, 0xe9);
	mipi_dsi_dcs_write_seq(dsi, 0xde, 0x02);
	mipi_dsi_dcs_write_seq(dsi, 0xc2, 0x00, 0x20, 0x38, 0x38, 0x9f, 0x43,
			       0x98, 0x00);
	mipi_dsi_dcs_write_seq(dsi, 0xc1, 0x04, 0x14);
	mipi_dsi_dcs_write_seq(dsi, 0xcf, 0x00, 0x00, 0x04);
	mipi_dsi_dcs_write_seq(dsi, 0xde, 0x03);
	mipi_dsi_dcs_write_seq(dsi, 0xc7, 0x50);
	mipi_dsi_dcs_write_seq(dsi, 0xde, 0x00);
	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_SET_TEAR_ON);

	return 0;
}

static int jd9522z_prepare(struct drm_panel *panel)
{
	struct jd9522z *ctx = panel_to_jd9522z(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	int ret;

	if (ctx->prepared)
		return 0;

	ret = jd9522z_init(ctx);
	if (ret < 0)
		return ret;

	ret = mipi_dsi_dcs_exit_sleep_mode(dsi);
	if (ret < 0)
		return ret;
	msleep(120);

	ctx->prepared = true;

	return 0;
}

static int jd9522z_enable(struct drm_panel *panel)
{
	struct jd9522z *ctx = panel_to_jd9522z(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	int ret;

	ret = mipi_dsi_dcs_set_display_on(dsi);
	if (ret < 0)
		return ret;
	msleep(50);

	return 0;
}

static int jd9522z_disable(struct drm_panel *panel)
{
	struct jd9522z *ctx = panel_to_jd9522z(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	return mipi_dsi_dcs_set_display_off(dsi);
}

static int jd9522z_unprepare(struct drm_panel *panel)
{
	struct jd9522z *ctx = panel_to_jd9522z(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	int ret;

	if (!ctx->prepared)
		return 0;

	ret = mipi_dsi_dcs_enter_sleep_mode(dsi);
	if (ret < 0)
		return ret;

	ctx->prepared = false;

	return 0;
}

static int jd9522z_get_modes(struct drm_panel *panel,
			     struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev,
							   &jd9522z_mode);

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

static const struct drm_panel_funcs jd9522z_funcs = {
	.prepare = jd9522z_prepare,
	.enable = jd9522z_enable,
	.disable = jd9522z_disable,
	.unprepare = jd9522z_unprepare,
	.get_modes = jd9522z_get_modes,
};

static int jd9522z_probe(struct mipi_dsi_device *dsi)
{
	struct jd9522z *ctx;
	int ret;

	ctx = devm_kzalloc(&dsi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dsi->dev;

	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST;

	drm_panel_init(&ctx->panel, &dsi->dev, &jd9522z_funcs,
		       DRM_MODE_CONNECTOR_DSI);

	ret = drm_panel_of_backlight(&ctx->panel);
	if (ret < 0)
		return dev_err_probe(&dsi->dev, ret, "failed to get backlight\n");

	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		dev_err(&dsi->dev, "mipi_dsi_attach failed: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void jd9522z_remove(struct mipi_dsi_device *dsi)
{
	struct jd9522z *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(dsi);
	if (ret < 0)
		dev_err(&dsi->dev, "failed to detach from DSI host: %d\n",
			ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id jd9522z_of_match[] = {
	{ .compatible = "jadard,jd9522z" },
	{ }
};
MODULE_DEVICE_TABLE(of, jd9522z_of_match);

static struct mipi_dsi_driver jd9522z_driver = {
	.driver = {
		.name = "panel-jadard-jd9522z",
		.of_match_table = jd9522z_of_match,
	},
	.probe = jd9522z_probe,
	.remove = jd9522z_remove,
};
module_mipi_dsi_driver(jd9522z_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Jadard JD9522Z 1080x1920 DSI panel driver");
MODULE_LICENSE("GPL");
