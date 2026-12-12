// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/gpio/consumer.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/types.h>

#include <video/mipi_display.h>

#include <drm/drm_crtc.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

struct ek79007ad {
	struct device *dev;
	struct drm_panel panel;
	struct gpio_desc *enable_gpio;
	struct gpio_desc *reset_gpio;
	struct backlight_device *backlight;
	bool prepared;
};

static inline struct ek79007ad *panel_to_ek79007ad(struct drm_panel *panel)
{
	return container_of(panel, struct ek79007ad, panel);
}

static const struct drm_display_mode ek79007ad_mode = {
	.hdisplay	= 1024,
	.hsync_start	= 1024 + 50,
	.hsync_end	= 1024 + 50 + 20,
	.htotal		= 1024 + 50 + 20 + 100,

	.vdisplay	= 600,
	.vsync_start	= 600 + 40,
	.vsync_end	= 600 + 40 + 4,
	.vtotal		= 600 + 40 + 4 + 8,
	.clock		= 47000,
	.width_mm	= 154,
	.height_mm	= 86,
};

static int ek79007ad_prepare(struct drm_panel *panel)
{
	struct ek79007ad *ctx = panel_to_ek79007ad(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	if (ctx->reset_gpio) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		msleep(120);
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		msleep(120);
	}

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_SOFT_RESET);
	msleep(20);

	mipi_dsi_dcs_write_seq(dsi, 0xb0, 0x80);
	msleep(10);
	mipi_dsi_dcs_write_seq(dsi, 0xb1, 0x00);
	msleep(10);
	mipi_dsi_dcs_write_seq(dsi, 0xb2, 0x00);
	msleep(10);
	mipi_dsi_dcs_write_seq(dsi, 0xb3, 0x00);
	msleep(10);

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_SET_ADDRESS_MODE, 0x01);
	msleep(10);

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_EXIT_SLEEP_MODE);
	msleep(120);

	ctx->prepared = true;
	return 0;
}

static int ek79007ad_enable(struct drm_panel *panel)
{
	struct ek79007ad *ctx = panel_to_ek79007ad(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_SET_DISPLAY_ON);
	msleep(20);

	if (ctx->enable_gpio)
		gpiod_set_value_cansleep(ctx->enable_gpio, 1);

	if (ctx->backlight)
		backlight_enable(ctx->backlight);

	return 0;
}

static int ek79007ad_disable(struct drm_panel *panel)
{
	struct ek79007ad *ctx = panel_to_ek79007ad(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	if (ctx->backlight)
		backlight_disable(ctx->backlight);

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_SET_DISPLAY_OFF);

	if (ctx->enable_gpio)
		gpiod_set_value_cansleep(ctx->enable_gpio, 0);

	return 0;
}

static int ek79007ad_unprepare(struct drm_panel *panel)
{
	struct ek79007ad *ctx = panel_to_ek79007ad(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);

	if (!ctx->prepared)
		return 0;

	mipi_dsi_dcs_write_seq(dsi, MIPI_DCS_ENTER_SLEEP_MODE);

	ctx->prepared = false;
	return 0;
}

static int ek79007ad_get_modes(struct drm_panel *panel,
			       struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev,
							   &ek79007ad_mode);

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

static const struct drm_panel_funcs ek79007ad_funcs = {
	.prepare = ek79007ad_prepare,
	.enable = ek79007ad_enable,
	.disable = ek79007ad_disable,
	.unprepare = ek79007ad_unprepare,
	.get_modes = ek79007ad_get_modes,
};

static int ek79007ad_probe(struct mipi_dsi_device *dsi)
{
	struct ek79007ad *ctx;
	int ret;

	ctx = devm_kzalloc(&dsi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dsi->dev;

	ctx->enable_gpio = devm_gpiod_get_optional(&dsi->dev, "enable",
						   GPIOD_OUT_LOW);
	if (IS_ERR(ctx->enable_gpio))
		return dev_err_probe(&dsi->dev, PTR_ERR(ctx->enable_gpio),
				     "failed to get enable GPIO\n");

	ctx->reset_gpio = devm_gpiod_get_optional(&dsi->dev, "reset",
						  GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(&dsi->dev, PTR_ERR(ctx->reset_gpio),
				     "failed to get reset GPIO\n");

	ctx->backlight = devm_of_find_backlight(&dsi->dev);
	if (IS_ERR(ctx->backlight))
		return dev_err_probe(&dsi->dev, PTR_ERR(ctx->backlight),
				     "failed to get backlight\n");

	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST;

	drm_panel_init(&ctx->panel, &dsi->dev, &ek79007ad_funcs,
		       DRM_MODE_CONNECTOR_DSI);
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		dev_err(&dsi->dev, "mipi_dsi_attach failed: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void ek79007ad_remove(struct mipi_dsi_device *dsi)
{
	struct ek79007ad *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(dsi);
	if (ret < 0)
		dev_err(&dsi->dev, "failed to detach from DSI host: %d\n",
			ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id ek79007ad_of_match[] = {
	{ .compatible = "fitipower,ek79007ad" },
	{ }
};
MODULE_DEVICE_TABLE(of, ek79007ad_of_match);

static struct mipi_dsi_driver ek79007ad_driver = {
	.driver = {
		.name = "panel-fitipower-ek79007ad",
		.of_match_table = ek79007ad_of_match,
	},
	.probe = ek79007ad_probe,
	.remove = ek79007ad_remove,
};
module_mipi_dsi_driver(ek79007ad_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("Fitipower EK79007AD panel driver");
MODULE_LICENSE("GPL");
