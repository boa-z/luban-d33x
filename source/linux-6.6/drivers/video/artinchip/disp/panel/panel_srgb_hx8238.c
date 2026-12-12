// SPDX-License-Identifier: GPL-2.0-only
/*
 * Driver for SRGB hx8238 panel.
 *
 * Copyright (C) 2020-2022 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/component.h>
#include <linux/platform_device.h>
#include <video/display_timing.h>
#include <dt-bindings/display/artinchip,aic-disp.h>

#include "panel_com.h"

#define PANEL_DEV_NAME		"panel_srgb_hx8238"

struct hx8238 {
	struct gpio_desc *cs;
	struct gpio_desc *scl;
	struct gpio_desc *sda;
};

static inline struct hx8238 *panel_to_hx8238(struct aic_panel *panel)
{
	return (struct hx8238 *)panel->panel_private;
}

static void
hx8238_transfer(struct hx8238 *hx8238, unsigned int data,
			unsigned char count, unsigned int mask)
{
	int i;

	for (i = 0; i < count; i++) {
		gpiod_set_value(hx8238->scl, 0);

		if (data & mask)
			gpiod_set_value(hx8238->sda, 1);
		else
			gpiod_set_value(hx8238->sda, 0);

		udelay(5);

		gpiod_set_value(hx8238->scl, 1);
		udelay(5);
		data <<= 1;
	}
}

static inline void
hx8238_send_cmd(struct hx8238 *hx8238, unsigned int data)
{
	hx8238_transfer(hx8238, data, 8, 0x80);
}

static inline void
hx8238_send_data(struct hx8238 *hx8238, unsigned int data)
{
	hx8238_transfer(hx8238, data, 16, 0x8000);
}

static void
hx8238_write(struct hx8238 *hx8238, unsigned char code, unsigned int data)
{
	gpiod_set_value(hx8238->cs, 1);
	gpiod_set_value(hx8238->scl, 1);
	gpiod_set_value(hx8238->sda, 1);
	aic_delay_us(50);
	gpiod_set_value(hx8238->cs, 0);
	aic_delay_us(50);

	hx8238_send_cmd(hx8238, (u32)code);
	hx8238_send_data(hx8238, data);

	gpiod_set_value(hx8238->scl, 0);
	aic_delay_us(5);

	gpiod_set_value(hx8238->cs, 1);
	gpiod_set_value(hx8238->scl, 1);
	gpiod_set_value(hx8238->sda, 1);
}

static void hx8238_init(struct hx8238 *hx8238)
{
	hx8238_write(hx8238, 0x70, 0x0001);
	hx8238_write(hx8238, 0x72, 0x6300);

	hx8238_write(hx8238, 0x70, 0x0002);
	hx8238_write(hx8238, 0x72, 0x0200);

	hx8238_write(hx8238, 0x70, 0x0003);
	hx8238_write(hx8238, 0x72, 0x6364);

	hx8238_write(hx8238, 0x70, 0x0004);
	hx8238_write(hx8238, 0x72, 0x0489);

	hx8238_write(hx8238, 0x70, 0x0005);
	hx8238_write(hx8238, 0x72, 0xBCC4);

	hx8238_write(hx8238, 0x70, 0x000A);
	hx8238_write(hx8238, 0x72, 0x4008);

	hx8238_write(hx8238, 0x70, 0x000B);
	hx8238_write(hx8238, 0x72, 0xD400);

	hx8238_write(hx8238, 0x70, 0x000D);
	hx8238_write(hx8238, 0x72, 0x3229);

	hx8238_write(hx8238, 0x70, 0x000E);
	hx8238_write(hx8238, 0x72, 0x3200);

	hx8238_write(hx8238, 0x70, 0x000F);
	hx8238_write(hx8238, 0x72, 0x0000);

	hx8238_write(hx8238, 0x70, 0x0016);
	hx8238_write(hx8238, 0x72, 0x9F80);

	hx8238_write(hx8238, 0x70, 0x0017);
	hx8238_write(hx8238, 0x72, 0x2212);

	hx8238_write(hx8238, 0x70, 0x001E);
	hx8238_write(hx8238, 0x72, 0x00D2);

	hx8238_write(hx8238, 0x70, 0x0030);
	hx8238_write(hx8238, 0x72, 0x0000);

	hx8238_write(hx8238, 0x70, 0x0031);
	hx8238_write(hx8238, 0x72, 0x0407);

	hx8238_write(hx8238, 0x70, 0x0032);
	hx8238_write(hx8238, 0x72, 0x0202);

	hx8238_write(hx8238, 0x70, 0x0033);
	hx8238_write(hx8238, 0x72, 0x0000);

	hx8238_write(hx8238, 0x70, 0x0034);
	hx8238_write(hx8238, 0x72, 0x0505);

	hx8238_write(hx8238, 0x70, 0x0035);
	hx8238_write(hx8238, 0x72, 0x0003);

	hx8238_write(hx8238, 0x70, 0x0036);
	hx8238_write(hx8238, 0x72, 0x0707);

	hx8238_write(hx8238, 0x70, 0x0037);
	hx8238_write(hx8238, 0x72, 0x0000);

	hx8238_write(hx8238, 0x70, 0x003A);
	hx8238_write(hx8238, 0x72, 0x0904);

	hx8238_write(hx8238, 0x70, 0x003B);
	hx8238_write(hx8238, 0x72, 0x0904);
}

static int panel_prepare(struct aic_panel *panel)
{
	struct hx8238 *hx8238 = panel_to_hx8238(panel);

	hx8238_init(hx8238);

	return panel_default_prepare(panel);
}

static struct aic_panel_funcs panel_funcs = {
	.disable = panel_default_disable,
	.unprepare = panel_default_unprepare,
	.prepare = panel_prepare,
	.enable = panel_default_enable,
	.get_video_mode = panel_default_get_video_mode,
	.register_callback = panel_register_callback,
};

/* Init the videomode parameter, dts will override the initial value. */
static struct videomode panel_vm = {
	.pixelclock = 15000000,
	.hactive = 320,
	.hfront_porch = 20,
	.hback_porch = 12,
	.hsync_len = 11,
	.vactive = 240,
	.vfront_porch = 8,
	.vback_porch = 6,
	.vsync_len = 16,
	.flags = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW |
		DISPLAY_FLAGS_DE_HIGH | DISPLAY_FLAGS_PIXDATA_POSEDGE
};

static struct panel_rgb rgb = {
	.mode = SRGB,
	.format = SRGB_8BIT,
};

static int panel_bind(struct device *dev,
			struct device *master, void *data)
{
	struct panel_comp *p;
	struct hx8238 *hx8238;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;

	ret = panel_parse_dts(p, dev);
	if (ret < 0)
		return ret;

	hx8238 = devm_kzalloc(dev, sizeof(*hx8238), GFP_KERNEL);
	if (!hx8238)
		return -ENOMEM;

	hx8238->cs = devm_gpiod_get(dev, "cs", GPIOD_OUT_HIGH);
	if (IS_ERR(hx8238->cs)) {
		pr_err("failed to get cs gpio\n");
		return PTR_ERR(hx8238->cs);
	}

	hx8238->sda = devm_gpiod_get(dev, "sda", GPIOD_OUT_HIGH);
	if (IS_ERR(hx8238->sda)) {
		pr_err("failed to get sda gpio\n");
		return PTR_ERR(hx8238->sda);
	}

	hx8238->scl = devm_gpiod_get(dev, "scl", GPIOD_OUT_HIGH);
	if (IS_ERR(hx8238->scl)) {
		pr_err("failed to get scl gpio\n");
		return PTR_ERR(hx8238->scl);
	}

	p->panel.rgb = &rgb;
	panel_init(p, dev, &panel_vm, &panel_funcs, hx8238);
	dev_set_drvdata(dev, p);
	return 0;
}

static const struct component_ops panel_com_ops = {
	.bind	= panel_bind,
	.unbind	= panel_default_unbind,
};

static int panel_probe(struct platform_device *pdev)
{
	dev_info(&pdev->dev, "%s()\n", __func__);
	return component_add(&pdev->dev, &panel_com_ops);
}

static int panel_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &panel_com_ops);
	return 0;
}

static const struct of_device_id panal_of_table[] = {
	{.compatible = "artinchip,aic-general-rgb-panel"},
	{ /* sentinel */}
};
MODULE_DEVICE_TABLE(of, panal_of_table);

static struct platform_driver panel_driver = {
	.probe = panel_probe,
	.remove = panel_remove,
	.driver = {
		.name = PANEL_DEV_NAME,
		.of_match_table = panal_of_table,
	},
};

module_platform_driver(panel_driver);

MODULE_AUTHOR("Huahui Mai <huahui.mai@artinchip.com>");
MODULE_DESCRIPTION("AIC-" PANEL_DEV_NAME);
MODULE_LICENSE("GPL");
