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

#define ST77903_CLOCK	6000

static struct artinchip_dbi_spi_config st77903_spi = {
	.code1_cfg = 0xD8,
	.qspi_mode = 0x1,
	.vbp_num = 20,
	.code = {0xDE, 0x0, 0x0},
};

static struct artinchip_dbi_panel_config st77903_config = {
	.dbi_mode = SPI,
	.dbi_format = SPI_4SDA_RGB666,
	.first_line = 0x61,
	.other_line = 0x60,
	.spi = &st77903_spi,
};

struct st77903 {
	struct device *dev;
	struct drm_panel panel;
	bool prepared;
};

static const struct drm_display_mode st77903_mode = {
	.hdisplay	= 240,
	.hsync_start	= 240 + 20,
	.hsync_end	= 240 + 20 + 20,
	.htotal		= 240 + 20 + 20 + 20,
	.vdisplay	= 321,
	.vsync_start	= 321 + 20,
	.vsync_end	= 321 + 20 + 10,
	.vtotal		= 321 + 20 + 20 + 10,
	.clock		= ST77903_CLOCK,
	.flags		= DRM_MODE_FLAG_NVSYNC | DRM_MODE_FLAG_NHSYNC,
	.width_mm	= 36,
	.height_mm	= 78,
};

static inline struct st77903 *panel_to_st77903(struct drm_panel *panel)
{
	return container_of(panel, struct st77903, panel);
}

static int st77903_unprepare(struct drm_panel *panel)
{
	struct st77903 *ctx = panel_to_st77903(panel);

	if (!ctx->prepared)
		return 0;

	ctx->prepared = false;
	return 0;
}

static int st77903_prepare(struct drm_panel *panel)
{
	struct st77903 *ctx = panel_to_st77903(panel);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(ctx->dev);

	mipi_dbi_write_seq(dbi, 0xf0, 0xc3);
	mipi_dbi_write_seq(dbi, 0xf0, 0x96);
	mipi_dbi_write_seq(dbi, 0xf0, 0xa5);
	mipi_dbi_write_seq(dbi, 0xe9, 0x20);

	mipi_dbi_write_seq(dbi, 0xe7, 0x80, 0x77, 0x1f, 0xcc);
	mipi_dbi_write_seq(dbi, 0xc1, 0x00, 0x0a, 0xac, 0x11);
	mipi_dbi_write_seq(dbi, 0xc2, 0x00, 0x0a, 0xac, 0x11);
	mipi_dbi_write_seq(dbi, 0xc3, 0x66, 0x04, 0x77, 0x01);
	mipi_dbi_write_seq(dbi, 0xc4, 0x66, 0x04, 0x77, 0x01);
	mipi_dbi_write_seq(dbi, 0xc5, 0x40);
	mipi_dbi_write_seq(dbi, 0xc8, 0x3e, 0x08, 0x08, 0x08, 0xa5);
	mipi_dbi_write_seq(dbi, 0xe0, 0xf3, 0x0f, 0x12, 0x05, 0x07, 0x03, 0x32, 0x44,
		0x4a, 0x09, 0x14, 0x14, 0x2e, 0x33);
	mipi_dbi_write_seq(dbi, 0xe1, 0xf3, 0x0f, 0x13, 0x05, 0x07, 0x03, 0x32,
		0x33, 0x4a, 0x08, 0x14, 0x14, 0x2e, 0x33);
	mipi_dbi_write_seq(dbi, 0xe5, 0x9a, 0xf5, 0x95, 0x34, 0x22, 0x25, 0x10, 0x25,
		0x25, 0x25, 0x25, 0x25, 0x25, 0x25);
	mipi_dbi_write_seq(dbi, 0xe6, 0x9a, 0xf5, 0x95, 0x57, 0x22, 0x25, 0x10, 0x22, 0x22,
		0x22, 0x22, 0x22, 0x22, 0x22);
	mipi_dbi_write_seq(dbi, 0xec, 0x40, 0x07);
	mipi_dbi_write_seq(dbi, 0x36, 0x04);
	mipi_dbi_write_seq(dbi, 0xb2, 0x10);
	mipi_dbi_write_seq(dbi, 0xb3, 0x01);
	mipi_dbi_write_seq(dbi, 0xb4, 0x00);
	mipi_dbi_write_seq(dbi, 0xb5, 0x00, 0x04, 0x00, 0x04);
	mipi_dbi_write_seq(dbi, 0xa5, 0x00, 0x01, 0x40, 0x00, 0x00, 0x17, 0x2a, 0x0a, 0x02);
	mipi_dbi_write_seq(dbi, 0xa6, 0xa0, 0x12, 0x40, 0x01, 0x00, 0x11, 0x2a, 0x0a, 0x02);
	mipi_dbi_write_seq(dbi, 0xba, 0x59, 0x02, 0x03, 0x00, 0x22, 0x02, 0x00);
	mipi_dbi_write_seq(dbi, 0xbb, 0x00, 0x35, 0x00, 0x35, 0x88, 0x8b, 0x0b, 0x00);
	mipi_dbi_write_seq(dbi, 0xbc, 0x00, 0x35, 0x00, 0x35, 0x88, 0x8b, 0x0b, 0x00);
	mipi_dbi_write_seq(dbi, 0xbd, 0x44, 0xff, 0xff, 0xff, 0x15, 0x51, 0xff, 0xff, 0x87, 0xff, 0x02);
	mipi_dbi_write_seq(dbi, 0xf9, 0x3c);
	mipi_dbi_write_seq(dbi, 0xb6, 0x9f, 0x1d);
	mipi_dbi_write_seq(dbi, 0xd5, 0x00, 0x08);
	mipi_dbi_write_seq(dbi, 0x3a, 0x07);
	mipi_dbi_write_seq(dbi, 0x35, 0x00);
	mipi_dbi_write_seq(dbi, 0x20);
	mipi_dbi_write_seq(dbi, 0x11);
	msleep(120);
	mipi_dbi_write_seq(dbi, 0x29);

	msleep(120);

	ctx->prepared = true;

	return 0;
}

static int st77903_get_modes(struct drm_panel *panel,
				  struct drm_connector *connector)
{
	struct st77903 *ctx = panel_to_st77903(panel);
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &st77903_mode);
	if (!mode) {
		dev_err(ctx->dev, "failed to add mode %ux%u@%u\n",
			st77903_mode.hdisplay, st77903_mode.vdisplay,
		drm_mode_vrefresh(&st77903_mode));
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;

	connector->display_info.width_mm = mode->width_mm;
	connector->display_info.height_mm = mode->height_mm;

	drm_mode_probed_add(connector, mode);

	return 1; /* Number of modes */
}

static const struct drm_panel_funcs st77903_funcs = {
	.unprepare = st77903_unprepare,
	.prepare = st77903_prepare,
	.get_modes = st77903_get_modes,
};

static int st77903_probe(struct mipi_dbi_device *dbi)
{
	struct st77903 *ctx;
	int ret;

	ctx = devm_kzalloc(&dbi->dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = &dbi->dev;
	mipi_dbi_set_drvdata(dbi, ctx);

	dbi->format = MIPI_DBI_FMT_RGB666;

	drm_panel_init(&ctx->panel, &dbi->dev, &st77903_funcs,
				DRM_MODE_CONNECTOR_Unknown);

	dev_set_drvdata(&dbi->dev, &st77903_config);

	drm_panel_add(&ctx->panel);

	ret = mipi_dbi_attach(dbi);
	if (ret < 0) {
		dev_err(&dbi->dev, "mipi_dbi_attach failed: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void st77903_remove(struct mipi_dbi_device *dbi)
{
	struct st77903 *ctx = mipi_dbi_get_drvdata(dbi);
	int ret;

	ret = mipi_dbi_detach(dbi);
	if (ret < 0)
		dev_err(&dbi->dev, "failed to detach from DBI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id st77903_of_match[] = {
	{
		.compatible = "panel-sitronix-st77903",
	},
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, st77903_of_match);

static struct mipi_dbi_driver st77903_driver = {
	.driver = {
		.name = "panel-sitronix-st77903",
		.of_match_table = st77903_of_match,
	},
	.probe = st77903_probe,
	.remove = st77903_remove,
};
module_mipi_dbi_driver(st77903_driver);
