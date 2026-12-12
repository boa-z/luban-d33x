// SPDX-License-Identifier: GPL-2.0-only
/*
 * Driver for Fitipower EK79007AD DSI panel.
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <video.h>
#include <linux/fb.h>

#include "panel_dsi.h"

#define PANEL_DEV_NAME		"panel-fitipower-ek79007ad"

struct ek79007ad {
	struct gpio_desc reset_gpio;
};

static inline struct ek79007ad *panel_to_ek79007ad(struct aic_panel *panel)
{
	return (struct ek79007ad *)panel->panel_private;
}

static int panel_enable(struct aic_panel *panel)
{
	struct ek79007ad *ek79007ad = panel_to_ek79007ad(panel);
	int ret;

	panel_di_enable(panel, 0);

	if (dm_gpio_is_valid(&ek79007ad->reset_gpio)) {
		dm_gpio_set_value(&ek79007ad->reset_gpio, 1);
		aic_delay_ms(120);
		dm_gpio_set_value(&ek79007ad->reset_gpio, 0);
		aic_delay_ms(120);
	}

	panel_dsi_send_prepare(panel);

	panel_dsi_dcs_send_seq(panel, MIPI_DCS_SOFT_RESET);
	aic_delay_ms(20);

	panel_dsi_dcs_send_seq(panel, 0xb0, 0x80);
	aic_delay_ms(10);
	panel_dsi_dcs_send_seq(panel, 0xb1, 0x00);
	aic_delay_ms(10);
	panel_dsi_dcs_send_seq(panel, 0xb2, 0x00);
	aic_delay_ms(10);
	panel_dsi_dcs_send_seq(panel, 0xb3, 0x00);
	aic_delay_ms(10);

	panel_dsi_dcs_send_seq(panel, MIPI_DCS_SET_ADDRESS_MODE, 0x01);
	aic_delay_ms(10);

	ret = panel_dsi_dcs_exit_sleep_mode(panel);
	if (ret < 0) {
		dev_err(panel->dev, "Failed to exit sleep mode: %d\n", ret);
		return ret;
	}
	aic_delay_ms(120);

	ret = panel_dsi_dcs_set_display_on(panel);
	if (ret < 0) {
		dev_err(panel->dev, "Failed to set display on: %d\n", ret);
		return ret;
	}
	aic_delay_ms(20);

	panel_de_timing_enable(panel, 0);
	panel_dsi_setup_realmode(panel);
	panel_backlight_enable(panel, 0);
	return 0;
}

static struct aic_panel_funcs panel_funcs = {
	.prepare = panel_default_prepare,
	.enable = panel_enable,
	.get_video_mode = panel_default_get_video_mode,
	.register_callback = panel_register_callback,
};

static struct fb_videomode panel_vm = {
	.pixclock = 47000000,
	.xres = 1024,
	.right_margin = 50,
	.left_margin = 100,
	.hsync_len = 20,
	.yres = 600,
	.lower_margin = 40,
	.upper_margin = 8,
	.vsync_len = 4,
	.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW |
		DISPLAY_FLAGS_DE_HIGH | DISPLAY_FLAGS_PIXDATA_POSEDGE
};

static struct panel_dsi dsi = {
	.format = DSI_FMT_RGB888,
	.mode = DSI_MOD_VID_BURST,
	.lane_num = 4,
};

static int panel_probe(struct udevice *dev)
{
	struct panel_priv *priv = dev_get_priv(dev);
	struct ek79007ad *ek79007ad;
	int ret;

	ek79007ad = malloc(sizeof(*ek79007ad));
	if (!ek79007ad)
		return -ENOMEM;

	memset(ek79007ad, 0, sizeof(*ek79007ad));

	ret = panel_parse_dts(dev);
	if (ret < 0) {
		free(ek79007ad);
		return ret;
	}

	/* The reset line is optional */
	ret = gpio_request_by_name(dev, "reset-gpios", 0,
				   &ek79007ad->reset_gpio, GPIOD_IS_OUT);
	if (ret)
		debug("No reset gpio for the panel\n");

	priv->panel.dsi = &dsi;
	panel_init(priv, dev, &panel_vm, &panel_funcs, ek79007ad);

	return 0;
}

static const struct udevice_id panel_match_ids[] = {
	{.compatible = "fitipower,ek79007ad"},
	{ /* sentinel*/ },
};

U_BOOT_DRIVER(panel_fitipower_ek79007ad) = {
	.name      = PANEL_DEV_NAME,
	.id        = UCLASS_PANEL,
	.of_match  = panel_match_ids,
	.probe     = panel_probe,
	.priv_auto = sizeof(struct panel_priv),
};
