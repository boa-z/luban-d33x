// SPDX-License-Identifier: GPL-2.0
/*
 * panel driver for ic st7796s
 *
 * Copyright (C) 2023-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/component.h>
#include <linux/platform_device.h>
#include <video/display_timing.h>
#include <linux/spi/spi.h>
#include <dt-bindings/display/artinchip,aic-disp.h>

#include "panel_com.h"

#define PANEL_DEV_NAME		"panel_rgb_st7796s"

struct st7796s {
	struct gpio_desc *reset;
	struct spi_device *spi_dev;
};

static inline struct st7796s *panel_to_st7796s(struct aic_panel *panel)
{
	return (struct st7796s *)panel->panel_private;
}

static int panel_spi_transfer(struct spi_device *spi, u32 dc, u32 cmd, u32 data)
{
	struct spi_transfer tr = {
		.bits_per_word = 9,
		.speed_hz = 10000000,
		.len = 2,
	};
	struct spi_message m;
	u32 tx_buf;
	int ret;

	spi_message_init_with_transfers(&m, &tr, 1);

	if (dc)
		tx_buf = data | (0x1 << 8);
	else
		tx_buf = cmd & 0xFFFFFEFF;

	tr.tx_buf = &tx_buf;

	ret = spi_sync(spi, &m);
	if (ret) {
		pr_err("spi sync failed\n");
		return ret;
	}

	return 0;
}

static inline int panel_spi_write_cmd(struct spi_device *spi, u32 cmd)
{
	return panel_spi_transfer(spi, 0, cmd, 0);
}

static inline int panel_spi_write_data(struct spi_device *spi, u32 data)
{
	return panel_spi_transfer(spi, 1, 0, data);
}

static int panel_enable(struct aic_panel *panel)
{
	struct st7796s *st7796s = panel_to_st7796s(panel);
	struct spi_device *spi = st7796s->spi_dev;

	gpiod_set_value(st7796s->reset, 0);
	mdelay(240);
	gpiod_set_value(st7796s->reset, 1);
	mdelay(240);

	panel_spi_write_cmd(spi, 0x01);
	mdelay(240);

	panel_spi_write_cmd(spi, 0x11);
	mdelay(240);

	panel_spi_write_cmd(spi, 0xF0);
	panel_spi_write_data(spi, 0xC3);

	panel_spi_write_cmd(spi, 0xF0);
	panel_spi_write_data(spi, 0x96);

	panel_spi_write_cmd(spi, 0x36);
	panel_spi_write_data(spi, 0x48);

	panel_spi_write_cmd(spi, 0x3A);
	panel_spi_write_data(spi, 0x66);

	panel_spi_write_cmd(spi, 0xB0);
	panel_spi_write_data(spi, 0x82);

	panel_spi_write_cmd(spi, 0xB4);
	panel_spi_write_data(spi, 0x01);

	panel_spi_write_cmd(spi, 0xB6);
	panel_spi_write_data(spi, 0x20);
	panel_spi_write_data(spi, 0x02);
	panel_spi_write_data(spi, 0x3B);

	panel_spi_write_cmd(spi, 0xC2);
	panel_spi_write_data(spi, 0xA7);

	panel_spi_write_cmd(spi, 0xC5);
	panel_spi_write_data(spi, 0x3c);

	panel_spi_write_cmd(spi, 0xC6);
	panel_spi_write_data(spi, 0x00);

	panel_spi_write_cmd(spi, 0xE0);
	panel_spi_write_data(spi, 0xF0);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x02);
	panel_spi_write_data(spi, 0x0A);
	panel_spi_write_data(spi, 0x0D);
	panel_spi_write_data(spi, 0x1D);
	panel_spi_write_data(spi, 0x35);
	panel_spi_write_data(spi, 0X55);
	panel_spi_write_data(spi, 0x45);
	panel_spi_write_data(spi, 0x3C);
	panel_spi_write_data(spi, 0x17);
	panel_spi_write_data(spi, 0x17);
	panel_spi_write_data(spi, 0x18);
	panel_spi_write_data(spi, 0x1B);

	panel_spi_write_cmd(spi, 0xE1);
	panel_spi_write_data(spi, 0xF0);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x02);
	panel_spi_write_data(spi, 0x07);
	panel_spi_write_data(spi, 0x06);
	panel_spi_write_data(spi, 0x04);
	panel_spi_write_data(spi, 0x2E);
	panel_spi_write_data(spi, 0x44);
	panel_spi_write_data(spi, 0x45);
	panel_spi_write_data(spi, 0x0B);
	panel_spi_write_data(spi, 0x17);
	panel_spi_write_data(spi, 0x16);
	panel_spi_write_data(spi, 0x18);
	panel_spi_write_data(spi, 0x1B);

	panel_spi_write_cmd(spi, 0xE8);
	panel_spi_write_data(spi, 0x40);
	panel_spi_write_data(spi, 0x8A);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x29);
	panel_spi_write_data(spi, 0x19);
	panel_spi_write_data(spi, 0xA5);
	panel_spi_write_data(spi, 0x33);

	panel_spi_write_cmd(spi, 0xF0);
	panel_spi_write_data(spi, 0x3C);

	panel_spi_write_cmd(spi, 0xF0);
	panel_spi_write_data(spi, 0x69);
	mdelay(240);

	panel_spi_write_cmd(spi, 0x2A);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x01);
	panel_spi_write_data(spi, 0x40);

	panel_spi_write_cmd(spi,  0x2B);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x00);
	panel_spi_write_data(spi, 0x01);
	panel_spi_write_data(spi, 0xE0);

	panel_spi_write_cmd(spi, 0x29);
	mdelay(120);

	panel_di_enable(panel, 0);
	panel_de_timing_enable(panel, 600);
	panel_backlight_enable(panel, 0);
	return 0;
}

static int panel_disable(struct aic_panel *panel)
{
	struct st7796s *st7796s = panel_to_st7796s(panel);

	panel_default_disable(panel);

	gpiod_set_value(st7796s->reset, 0);

	return 0;
}

static struct aic_panel_funcs panel_funcs = {
	.disable = panel_disable,
	.unprepare = panel_default_unprepare,
	.prepare = panel_default_prepare,
	.enable = panel_enable,
	.get_video_mode = panel_default_get_video_mode,
	.register_callback = panel_register_callback,
};

/* Init the videomode parameter, dts will override the initial value. */
static struct videomode panel_vm = {
	.pixelclock = 9000000,
	.hactive = 320,
	.hfront_porch = 5,
	.hback_porch = 30,
	.hsync_len = 10,
	.vactive = 480,
	.vfront_porch = 5,
	.vback_porch = 7,
	.vsync_len = 5,
	.flags = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW |
		DISPLAY_FLAGS_DE_HIGH | DISPLAY_FLAGS_PIXDATA_POSEDGE
};

static struct panel_rgb rgb = {
	.mode = 0,
	.format = 0,
	.clock_phase = 1,
	.data_mirror = 0,
	.data_order = 0,
};

static int panel_bind(struct device *dev,
			struct device *master, void *data)
{
	struct spi_device *spi_dev = to_spi_device(dev);
	struct st7796s *st7796s;
	struct panel_comp *p;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;

	st7796s = devm_kzalloc(dev, sizeof(*st7796s), GFP_KERNEL);
	if (!st7796s)
		return -ENOMEM;

	st7796s->spi_dev = spi_dev;
	spi_dev->bits_per_word = 9;
	spi_dev->mode |= SPI_3WIRE;

	ret = spi_setup(spi_dev);
	if (ret < 0) {
		pr_err("spi setup failed.\n");
		return ret;
	}

	if (panel_parse_dts(p, dev) < 0)
		return -1;

	p->panel.rgb = &rgb;
	panel_init(p, dev, &panel_vm, &panel_funcs, st7796s);

	dev_set_drvdata(dev, p);
	return 0;
}

static const struct component_ops panel_com_ops = {
	.bind	= panel_bind,
	.unbind	= panel_default_unbind,
};

static int panel_probe(struct spi_device *pdev)
{
	dev_info(&pdev->dev, "%s()\n", __func__);
	return component_add(&pdev->dev, &panel_com_ops);
}

static void panel_remove(struct spi_device *pdev)
{
	component_del(&pdev->dev, &panel_com_ops);
}

static const struct of_device_id panel_spi_of_match[] = {
	{.compatible = "panel-spi-st7796s"},
	{},
};
MODULE_DEVICE_TABLE(of, panel_spi_of_match);

static const struct spi_device_id panel_spi_id[] = {
	{ "panel-spi-st7796s", 0 },
	{ },
};
MODULE_DEVICE_TABLE(spi, panel_spi_id);

static struct spi_driver panel_spi = {
	.driver = {
		.name = "panel-spi-st7796s",
		.owner = THIS_MODULE,
		.of_match_table = panel_spi_of_match,
	},
	.id_table = panel_spi_id,
	.probe = panel_probe,
	.remove = panel_remove,
};
module_spi_driver(panel_spi);

MODULE_AUTHOR("Huahui Mai <huahui.mai@artinchip.com>");
MODULE_DESCRIPTION("AIC-" PANEL_DEV_NAME);
MODULE_LICENSE("GPL");
