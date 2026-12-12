// SPDX-License-Identifier: GPL-2.0-only
/*
 * Novatek NT35523 MIPI-DSI panel driver
 *
 * Copyright (c) 2026, Artinchip Technology Co., Ltd
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_graph.h>

#include <video/mipi_display.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

struct nt35523 {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi[2];
	struct gpio_desc *reset_gpio;
	struct gpio_desc *enable_gpio;
	bool prepared;
};

static inline struct nt35523 *to_nt35523(struct drm_panel *panel)
{
	return container_of(panel, struct nt35523, panel);
}

struct nt35523_dual_dsi_ctx {
	struct mipi_dsi_device *dsi[2];
	struct device *dev;
	int accum_err;
};

static void nt35523_dual_dcs_write_buf(struct nt35523_dual_dsi_ctx *ctx,
					const void *data, size_t len)
{
	int i, ret;

	if (ctx->accum_err)
		return;

	for (i = 0; i < 2; i++) {
		ret = mipi_dsi_dcs_write_buffer(ctx->dsi[i], data, len);
		if (ret < 0) {
			dev_err_ratelimited(ctx->dev,
				"DSI%d DCS %#02x failed: %d\n", i, *(u8 *)data, ret);
			if (!ctx->accum_err)
				ctx->accum_err = ret;
		}
	}
}

#define nt35523_dual_dcs_write_seq(ctx, cmd, seq...)                           \
	do {                                                                   \
		static const u8 d[] = { cmd, ##seq };                          \
		nt35523_dual_dcs_write_buf((ctx), d, ARRAY_SIZE(d));           \
	} while (0)

static void nt35523_reset(struct nt35523 *ctx)
{
	usleep_range(10000, 11000);

	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(30000, 51000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(30000, 51000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(30000, 51000);
}

static struct nt35523_dual_dsi_ctx nt35523_dual_ctx(struct nt35523 *ctx)
{
	return (struct nt35523_dual_dsi_ctx) {
		.dsi = { ctx->dsi[0], ctx->dsi[1] },
		.dev = &ctx->dsi[0]->dev,
		.accum_err = 0,
	};
}

static int nt35523_init(struct nt35523 *ctx)
{
	struct nt35523_dual_dsi_ctx dctx = nt35523_dual_ctx(ctx);

	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_EXIT_SLEEP_MODE);
	msleep(200);

	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_SET_DISPLAY_BRIGHTNESS, 0xff);
	nt35523_dual_dcs_write_seq(&dctx, 0x55, 0x02);
	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_WRITE_CONTROL_DISPLAY, 0x2c);

	return dctx.accum_err;
}

static int nt35523_enable(struct drm_panel *panel)
{
	struct nt35523 *ctx = to_nt35523(panel);
	struct nt35523_dual_dsi_ctx dctx = nt35523_dual_ctx(ctx);

	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_SET_DISPLAY_ON);
	msleep(200);

	if (ctx->enable_gpio)
		gpiod_set_value_cansleep(ctx->enable_gpio, 1);

	return dctx.accum_err;
}

static int nt35523_disable(struct drm_panel *panel)
{
	struct nt35523 *ctx = to_nt35523(panel);
	struct nt35523_dual_dsi_ctx dctx = nt35523_dual_ctx(ctx);

	if (ctx->enable_gpio)
		gpiod_set_value_cansleep(ctx->enable_gpio, 0);
	msleep(120);

	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_SET_DISPLAY_OFF);
	msleep(200);

	return dctx.accum_err;
}

static int nt35523_prepare(struct drm_panel *panel)
{
	struct nt35523 *ctx = to_nt35523(panel);
	int ret;

	if (ctx->prepared)
		return 0;

	nt35523_reset(ctx);

	ret = nt35523_init(ctx);
	if (ret < 0) {
		dev_err(panel->dev, "Failed to initialize panel: %d\n", ret);
		return ret;
	}

	ctx->prepared = true;
	return 0;
}

static int nt35523_unprepare(struct drm_panel *panel)
{
	struct nt35523 *ctx = to_nt35523(panel);
	struct nt35523_dual_dsi_ctx dctx = nt35523_dual_ctx(ctx);

	if (!ctx->prepared)
		return 0;

	nt35523_dual_dcs_write_seq(&dctx, MIPI_DCS_ENTER_SLEEP_MODE);
	msleep(200);

	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);

	ctx->prepared = false;

	return dctx.accum_err;
}

static const struct drm_display_mode nt35523_default_mode = {
	.clock = 147000,
	.hdisplay = 1536,
	.hsync_start = 1536 + 180,
	.hsync_end = 1536 + 180 + 48,
	.htotal = 1536 + 180 + 48 + 180,
	.vdisplay = 2048,
	.vsync_start = 2048 + 14,
	.vsync_end = 2048 + 14 + 2,
	.vtotal = 2048 + 14 + 2 + 10,
	.width_mm = 150,
	.height_mm = 200,
};

static int nt35523_get_modes(struct drm_panel *panel,
			     struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &nt35523_default_mode);
	if (!mode)
		return -ENOMEM;

	drm_mode_set_name(mode);

	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.bpc = 8;
	connector->display_info.width_mm = mode->width_mm;
	connector->display_info.height_mm = mode->height_mm;

	return 1;
}

static const struct drm_panel_funcs nt35523_panel_funcs = {
	.enable = nt35523_enable,
	.disable = nt35523_disable,
	.prepare = nt35523_prepare,
	.unprepare = nt35523_unprepare,
	.get_modes = nt35523_get_modes,
};

static int nt35523_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct mipi_dsi_device_info dsi1_info = {
		.type = "NT35523",
		.channel = 0,
		.node = NULL,
	};
	struct device_node *dsi1_node;
	struct mipi_dsi_host *dsi1_host;
	struct nt35523 *ctx;
	int i, ret;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "Failed to get reset gpio\n");

	ctx->enable_gpio = devm_gpiod_get_optional(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->enable_gpio)) {
		ret = PTR_ERR(ctx->enable_gpio);
		if (ret == -EPROBE_DEFER)
			return ret;
		dev_warn(dev, "Failed to get enable gpio: %d\n", ret);
		ctx->enable_gpio = NULL;
	}

	dsi1_node = of_graph_get_remote_node(dsi->dev.of_node, 1, -1);
	if (!dsi1_node) {
		dev_err(dev, "Cannot get secondary DSI node\n");
		return -ENODEV;
	}

	dsi1_host = of_find_mipi_dsi_host_by_node(dsi1_node);
	of_node_put(dsi1_node);
	if (!dsi1_host)
		return dev_err_probe(dev, -EPROBE_DEFER,
				     "Cannot get secondary DSI host\n");

	ctx->dsi[1] = mipi_dsi_device_register_full(dsi1_host, &dsi1_info);
	if (IS_ERR(ctx->dsi[1])) {
		dev_err(dev, "Cannot register secondary DSI device\n");
		return PTR_ERR(ctx->dsi[1]);
	}

	ctx->dsi[0] = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	drm_panel_init(&ctx->panel, dev, &nt35523_panel_funcs,
		       DRM_MODE_CONNECTOR_DSI);

	ret = drm_panel_of_backlight(&ctx->panel);
	if (ret) {
		mipi_dsi_device_unregister(ctx->dsi[1]);
		return dev_err_probe(dev, ret, "Failed to get backlight\n");
	}

	drm_panel_add(&ctx->panel);

	for (i = 0; i < 2; i++) {
		ctx->dsi[i]->lanes = 4;
		ctx->dsi[i]->format = MIPI_DSI_FMT_RGB888;
		ctx->dsi[i]->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
					  MIPI_DSI_MODE_NO_EOT_PACKET | MIPI_DSI_MODE_LPM;

		ret = mipi_dsi_attach(ctx->dsi[i]);
		if (ret < 0)
			return dev_err_probe(dev, ret, "Cannot attach to DSI%d host\n", i);
	}

	return 0;
}

static void nt35523_remove(struct mipi_dsi_device *dsi)
{
	struct nt35523 *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(ctx->dsi[0]);
	if (ret < 0)
		dev_err(&dsi->dev, "Failed to detach from DSI0 host: %d\n", ret);

	ret = mipi_dsi_detach(ctx->dsi[1]);
	if (ret < 0)
		dev_err(&dsi->dev, "Failed to detach from DSI1 host: %d\n", ret);

	mipi_dsi_device_unregister(ctx->dsi[1]);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id nt35523_of_match[] = {
	{ .compatible = "artinchip,nt35523-dual-dsi" },
	{ }
};
MODULE_DEVICE_TABLE(of, nt35523_of_match);

static struct mipi_dsi_driver nt35523_driver = {
	.probe = nt35523_probe,
	.remove = nt35523_remove,
	.driver = {
		.name = "panel-novatek-nt35523",
		.of_match_table = nt35523_of_match,
	},
};
module_mipi_dsi_driver(nt35523_driver);

MODULE_AUTHOR("Artinchip Technology Co., Ltd");
MODULE_DESCRIPTION("Novatek NT35523 1536x2048 dual-DSI panel driver");
MODULE_LICENSE("GPL");
