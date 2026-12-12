// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */

#include <linux/component.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/pinctrl/consumer.h>
#include <linux/backlight.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/regulator/consumer.h>

#include <drm/drm_device.h>
#include <drm/drm_bridge.h>
#include <drm/drm_of.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_simple_kms_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_format_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_modes.h>
#include <drm/drm_rect.h>
#include <linux/iopoll.h>
#include <drm/drm_panel.h>
#include <drm/artinchip_mipi_dbi_host.h>

#include "artinchip_drm_drv.h"
#include "artinchip_dbi.h"
#include <dt-bindings/display/artinchip,aic-disp.h>
#include "artinchip_reg_util.h"

#define DBI_TIMEOUT_US	1000000
#define DBI_DELAY_US	1000

static int i8080_clk[] = {20, 30, 20, 15, 20, 10, 10, 10};
static int spi_clk[] = {72, 108, 108, 64, 96, 96, 16, 24, 24};

struct spi_cfg {
	unsigned int qspi_mode;
	unsigned int vbp_num;
	unsigned int code1_cfg;
	unsigned int code[3];
};

struct dbi_option {
	unsigned int type;
	unsigned int format;
	unsigned int first_line;
	unsigned int other_line;
	struct spi_cfg *spi;
};

struct artinchip_dbi {
	struct device *dev;
	struct drm_panel *panel;
	struct drm_encoder encoder;
	struct drm_connector connector;

	struct mipi_dbi_host host;

	struct dbi_option option;

	void __iomem *regs;
	struct clk *mclk;
	struct clk *sclk;
	struct clk *pclk;
	struct reset_control *reset;

	struct mipi_dbi_device	*device;
};

static inline struct artinchip_dbi *encoder_to_dbi(struct drm_encoder *encoder)
{
	return container_of(encoder, struct artinchip_dbi, encoder);
}

static inline struct artinchip_dbi *connector_to_dbi(struct drm_connector *connector)
{
	return container_of(connector, struct artinchip_dbi, connector);
}

static inline struct artinchip_dbi *host_to_artinchip_dbi(struct mipi_dbi_host *host)
{
	return container_of(host, struct artinchip_dbi, host);
}

static void drm_i8080_cmd_ctl(void __iomem *base, u32 first_line, u32 other_line)
{
	reg_set_bits(base + I8080_COMMAND_CTL,
			FIRST_LINE_COMMAND_MASK,
			FIRST_LINE_COMMAND(first_line));
	reg_set_bit(base + I8080_COMMAND_CTL, FIRST_LINE_COMMAND_CTL);

	reg_set_bits(base + I8080_COMMAND_CTL,
			OTHER_LINE_COMMAND_MASK,
			OTHER_LINE_COMMAND(other_line));
	reg_set_bit(base + I8080_COMMAND_CTL, OTHER_LINE_COMMAND_CTL);
}

static void drm_i8080_wr_cmd(void __iomem *base, u32 cmd)
{
	reg_write(base + I8080_WR_CMD, cmd);
}

static void drm_i8080_wr_data(void __iomem *base, u32 data)
{
	reg_write(base + I8080_WR_DATA, data);
}

static void drm_i8080_wr_ctl(void __iomem *base, u32 count, u32 start)
{
	reg_write(base + I8080_WR_CTL, count << 8 | start);
}

static void drm_i8080_rd_ctl(void __iomem *base, u32 count, u32 start)
{
	reg_write(base + I8080_RD_CTL, count << 8 | start);
}

static u32 drm_i8080_rd_data(void __iomem *base)
{
	return reg_read(base + I8080_RD_DATA);
}

static u32 drm_i8080_rd_fifo_depth(void __iomem *base)
{
	return reg_rd_bits(base + I8080_FIFO_DEPTH,
			DBI_I8080_RD_FIFO_DEPTH_MASK,
			DBI_I8080_RD_FIFO_DEPTH_SHIFT);
}

static u32 drm_i8080_wr_fifo_depth(void __iomem *base)
{
	return reg_rd_bits(base + I8080_FIFO_DEPTH,
			DBI_I8080_WR_FIFO_DEPTH_MASK,
			DBI_I8080_WR_FIFO_DEPTH_SHIFT);
}

static void drm_i8080_rd_fifo_flush(void __iomem *base)
{
	reg_set_bit(base + I8080_FIFO_DEPTH, DBI_I8080_RD_FIFO_FLUSH);
}

static void drm_i8080_wr_fifo_flush(void __iomem *base)
{
	reg_set_bit(base + I8080_FIFO_DEPTH, DBI_I8080_RD_FIFO_FLUSH);
}

static void drm_i8080_cmd_wr(void __iomem *base, u32 code, u32 count, const u8 *data)
{
	int i, ret;
	u32 val;

	drm_i8080_wr_cmd(base, code);

	for (i = 0; i < count; i++)
		drm_i8080_wr_data(base, *(data + i));

	drm_i8080_wr_ctl(base, count, 1);

	ret = readl_poll_timeout(base + I8080_STATUS, val,
		((val & (DBI_I8080_IDEL | DBI_I8080_TX_FIFO_EMPTY)) ==
			(DBI_I8080_IDEL | DBI_I8080_TX_FIFO_EMPTY)),
		DBI_DELAY_US, DBI_TIMEOUT_US);
	if (ret)
		DRM_ERROR("Timeout during wait i8080 write\n");
}

static void drm_qspi_code_cfg(void __iomem *base, u32 code1, u32 code2, u32 code3)
{
	reg_write(base + QSPI_CODE, code1 << 16 | code2 << 8 | code3);
}

static void drm_qspi_mode_cfg(void __iomem *base, u32 code1_cfg, u32 vbp_num, u32 qspi_mode)
{
	reg_set_bits(base + QSPI_MODE,
			CODE1_CFG_MASK,
			CODE1_CFG(code1_cfg));

	reg_set_bits(base + QSPI_MODE,
			VBP_NUM_MASK,
			VBP_NUM(vbp_num));
	if (qspi_mode)
		reg_set_bit(base + QSPI_MODE, QSPI_MODE_MASK);
	else
		reg_clr_bit(base + QSPI_MODE, QSPI_MODE_MASK);
}

static void drm_spi_cmd_ctl(void __iomem *base, u32 first_line, u32 other_line)
{
	reg_set_bits(base + SPI_COMMAND_CTL,
			FIRST_LINE_COMMAND_MASK,
			FIRST_LINE_COMMAND(first_line));
	reg_set_bit(base + SPI_COMMAND_CTL, FIRST_LINE_COMMAND_CTL);

	reg_set_bits(base + SPI_COMMAND_CTL,
			OTHER_LINE_COMMAND_MASK,
			OTHER_LINE_COMMAND(other_line));
	reg_set_bit(base + SPI_COMMAND_CTL, OTHER_LINE_COMMAND_CTL);
}

static void drm_spi_scl_cfg(void __iomem *base, u32 phase, u32 pol)
{
	reg_clr_bit(base + SPI_SCL_CFG, SCL_PHASE_CFG);

	if (phase)
		reg_set_bit(base + SPI_SCL_CFG, SCL_PHASE_CFG);
	else
		reg_clr_bit(base + SPI_SCL_CFG, SCL_PHASE_CFG);

	if (pol)
		reg_set_bit(base + SPI_SCL_CFG, SCL_POL);
	else
		reg_clr_bit(base + SPI_SCL_CFG, SCL_POL);
}

static void drm_spi_wr_cmd(void __iomem *base, u32 cmd)
{
	reg_write(base + SPI_WR_CMD, cmd);
}

static void drm_spi_wr_data(void __iomem *base, u32 data)
{
	reg_write(base + SPI_WR_DATA, data);
}

static void drm_spi_wr_ctl(void __iomem *base, u32 count, u32 start)
{
	reg_write(base + SPI_WR_CTL, count << 8 | start);
}

static void drm_spi_rd_ctl(void __iomem *base, u32 count, u32 start)
{
	reg_write(base + SPI_RD_CTL, count << 8 | start);
}

static u32 drm_spi_rd_data(void __iomem *base)
{
	return reg_read(base + SPI_RD_DATA);
}

static u32 drm_spi_rd_fifo_depth(void __iomem *base)
{
	return reg_rd_bits(base + SPI_FIFO_DEPTH,
			DBI_SPI_RD_FIFO_DEPTH_MASK,
			DBI_SPI_RD_FIFO_DEPTH_SHIFT);
}

static u32 drm_spi_wr_fifo_depth(void __iomem *base)
{
	return reg_rd_bits(base + SPI_FIFO_DEPTH,
			DBI_SPI_WR_FIFO_DEPTH_MASK,
			DBI_SPI_WR_FIFO_DEPTH_SHIFT);
}

static void drm_spi_rd_fifo_flush(void __iomem *base)
{
	reg_set_bit(base + SPI_FIFO_DEPTH, DBI_SPI_RD_FIFO_FLUSH);
}

static void drm_spi_wr_fifo_flush(void __iomem *base)
{
	reg_set_bit(base + SPI_FIFO_DEPTH, DBI_SPI_WR_FIFO_FLUSH);
}

static void drm_spi_cmd_wr(void __iomem *base, u32 code, u32 count, const u8 *data)
{
	int i, ret;
	u32 val;

	drm_spi_wr_cmd(base, code);

	for (i = 0; i < count; i++)
		drm_spi_wr_data(base, *(data + i));

	drm_spi_wr_ctl(base, count, 1);

	ret = readl_poll_timeout(base + SPI_STATUS, val,
		((val & (DBI_SPI_IDEL | DBI_SPI_TX_FIFO_EMPTY)) == 0x02),
		DBI_DELAY_US, DBI_TIMEOUT_US);
	if (ret)
		DRM_ERROR("Timeout during wait spi write\n");
}

static void aic_dbi_i8080_cfg(struct artinchip_dbi *dbi)
{
	struct dbi_option *option = &dbi->option;

	if (option->first_line || option->other_line)
		drm_i8080_cmd_ctl(dbi->regs, option->first_line,
				option->other_line);
}

static void aic_dbi_spi_cfg(struct artinchip_dbi *dbi)
{
	struct dbi_option *option = &dbi->option;
	struct spi_cfg *spi = option->spi;

	if (option->first_line || option->other_line)
		drm_spi_cmd_ctl(dbi->regs, option->first_line,
				option->other_line);

	if (spi) {
		drm_qspi_code_cfg(dbi->regs, spi->code[0],
				spi->code[1], spi->code[2]);
		drm_qspi_mode_cfg(dbi->regs, spi->code1_cfg,
				spi->vbp_num, spi->qspi_mode);
	}
}

static void artinchip_dbi_set_mode(struct artinchip_dbi *dbi)
{
	struct dbi_option *option = &dbi->option;

	reg_set_bits(dbi->regs + DBI_CTL,
			DBI_CTL_TYPE_MASK,
			DBI_CTL_TYPE(option->type));

	switch (option->type) {
	case I8080:
		reg_set_bits(dbi->regs + DBI_CTL,
				DBI_CTL_I8080_TYPE_MASK,
				DBI_CTL_I8080_TYPE(option->format));
		aic_dbi_i8080_cfg(dbi);
		break;
	case SPI:
		reg_set_bits(dbi->regs + DBI_CTL,
				DBI_CTL_SPI_TYPE_MASK,
				DBI_CTL_SPI_TYPE(
					option->format / SPI_MODE_NUM));
		reg_set_bits(dbi->regs + DBI_CTL,
				DBI_CTL_SPI_FORMAT_MASK,
				DBI_CTL_SPI_FORMAT(
					option->format % SPI_MODE_NUM));
		aic_dbi_spi_cfg(dbi);
		break;
	default:
		DRM_ERROR("ArtInChip DBI Mode Error\n");
		break;
	}

	DRM_DEBUG_ATOMIC("ArtInChip has been set mode\n");

}

static int artinchip_dbi_send_cmd(struct artinchip_dbi *dbi,
				u32 dt, const u8 *data, u32 len)
{
	struct dbi_option *option = &dbi->option;

	if (option->type == I8080)
		drm_i8080_cmd_wr(dbi->regs, dt, len, data);
	if (option->type == SPI)
		drm_spi_cmd_wr(dbi->regs, dt, len, data);

	return 0;
}

static void artinchip_dbi_enable(struct drm_encoder *encoder)
{
	struct artinchip_dbi *dbi = encoder_to_dbi(encoder);
	int ret;

	DRM_DEBUG_ATOMIC("DBI Encoder Enable\n");

	ret = reset_control_deassert(dbi->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert DBI reset\n");
		return;
	}

	ret = clk_prepare_enable(dbi->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable DBI mclk\n");
		reset_control_assert(dbi->reset);
		return;
	}

	pinctrl_pm_select_default_state(dbi->dev);

	artinchip_dbi_set_mode(dbi);

	reg_set_bit(dbi->regs + DBI_CTL, DBI_CTL_EN);

	if (dbi->panel) {
		drm_panel_prepare(dbi->panel);
		drm_panel_enable(dbi->panel);
	}
}

static void artinchip_dbi_disable(struct drm_encoder *encoder)
{
	struct artinchip_dbi *dbi = encoder_to_dbi(encoder);

	DRM_DEBUG_ATOMIC("DBI Encoder Disable\n");

	reg_clr_bit(dbi->regs + DBI_CTL, DBI_CTL_EN);

	if (dbi->panel) {
		drm_panel_disable(dbi->panel);
		drm_panel_unprepare(dbi->panel);
	}

	clk_disable_unprepare(dbi->mclk);
	reset_control_assert(dbi->reset);

	pinctrl_pm_select_sleep_state(dbi->dev);
}

static void
artinchip_dbi_atomic_mode_set(struct drm_encoder *encoder,
			      struct drm_crtc_state *crtc_state,
			      struct drm_connector_state *connector_state)
{
	struct artinchip_dbi *dbi = encoder_to_dbi(encoder);
	struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	struct dbi_option *option = &dbi->option;
	unsigned long pixclk = mode->clock * 1000;
	unsigned long serial_clk = 0;

	if (option->type == I8080)
		serial_clk = pixclk * i8080_clk[option->format];
	else if (option->type == SPI)
		serial_clk = pixclk * spi_clk[option->format];

	clk_set_rate(dbi->sclk, serial_clk);
	clk_set_rate(dbi->pclk, pixclk);

	DRM_DEBUG_ATOMIC("DBI serial clk rate: %ld", serial_clk);
}

static const struct drm_encoder_helper_funcs artinchip_dbi_encoder_funcs = {
	.atomic_mode_set = artinchip_dbi_atomic_mode_set,
	.enable = artinchip_dbi_enable,
	.disable = artinchip_dbi_disable,
};

static void artinchip_connector_destroy(struct drm_connector *connector)
{
	drm_connector_cleanup(connector);
}

static const struct drm_connector_funcs artinchip_connector_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = artinchip_connector_destroy,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static int artinchip_conn_get_modes(struct drm_connector *connector)
{
	struct artinchip_dbi *dbi = connector_to_dbi(connector);
	struct drm_panel *panel = dbi->panel;

	return drm_panel_get_modes(panel, connector);
}

static const struct drm_connector_helper_funcs artinchip_conn_helper_funcs = {
	.get_modes	= artinchip_conn_get_modes,
};

static int artinchip_dbi_parse_config(struct artinchip_dbi *dbi,
									  struct artinchip_dbi_panel_config *panel_config)
{
	struct dbi_option *option = &dbi->option;

	option->type = panel_config->dbi_mode;
	option->format = panel_config->dbi_format;
	option->first_line = panel_config->first_line;
	option->other_line = panel_config->other_line;

	if (option->type == SPI && panel_config->spi) {
			option->spi = devm_kzalloc(dbi->dev, sizeof(struct spi_cfg), GFP_KERNEL);
			if (!option->spi) {
				DRM_ERROR("Failed to allocate memory for spi configuration\n");
				return -ENOMEM;
			}

			option->spi->qspi_mode = panel_config->spi->qspi_mode;
			option->spi->vbp_num = panel_config->spi->vbp_num;
			option->spi->code1_cfg = panel_config->spi->code1_cfg;

			for (int i = 0; i < 3; i++) {
				option->spi->code[i] = panel_config->spi->code[i];
			}
		}

	return 0;
}

static struct artinchip_dbi_panel_config *artinchip_dbi_get_panel_config(struct drm_panel *panel)
{
    return (struct artinchip_dbi_panel_config *)dev_get_drvdata(panel->dev);
}


static int artinchip_dbi_bind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_dbi *dbi = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	struct drm_device *drm_dev = data;
	struct device_node *remote = NULL;
	struct drm_panel *panel;
	struct drm_bridge *bridge;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	struct artinchip_dbi_panel_config *panel_config;
	int ret;

	ret = drm_of_find_panel_or_bridge(dev->of_node, 1, 0, &panel, &bridge);
	if (ret) {
		DRM_DEV_ERROR(dev, "No panel found, DBI output disabled\n");
		return ret;
	}

	dbi->panel = panel;
	remote = dev->of_node;

	panel_config = artinchip_dbi_get_panel_config(panel);
	if (!panel_config) {
		DRM_DEV_ERROR(dev, "Failed to get panel configuration\n");
		return -EINVAL;
	}

	ret = artinchip_dbi_parse_config(dbi, panel_config);
	if (ret) {
		return ret;
	}

	encoder = &dbi->encoder;
	encoder->possible_crtcs = drm_of_find_possible_crtcs(drm_dev, np);
	if (encoder->possible_crtcs == 0) {
		DRM_ERROR("DBI find possible_crtcs: %d, no mask\n", encoder->possible_crtcs);
		return -EINVAL;
	}

	ret = drm_simple_encoder_init(drm_dev, encoder, DRM_MODE_ENCODER_NONE);
	if (ret < 0) {
		DRM_DEV_ERROR(dev,
				  "Failed to initialize encoder: %d\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &artinchip_dbi_encoder_funcs);

	connector = &dbi->connector;
	ret = drm_connector_init(drm_dev, connector,
					&artinchip_connector_funcs,
					DRM_MODE_CONNECTOR_Unknown);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to initialize connector\n");
		return ret;
	}

	drm_connector_helper_add(connector, &artinchip_conn_helper_funcs);

	ret = drm_connector_attach_encoder(connector, encoder);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to attach encoder\n");
		return ret;
	}

	DRM_DEBUG_ATOMIC("ArtInChip DBI has been bind\n");

	return 0;
}

static void artinchip_dbi_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_dbi *dbi = dev_get_drvdata(dev);

	DRM_ERROR("ArtInChip DBI unbind\n");

	drm_connector_cleanup(&dbi->connector);
	drm_encoder_cleanup(&dbi->encoder);
}

static const struct component_ops artinchip_dbi_component_ops = {
	.bind = artinchip_dbi_bind,
	.unbind = artinchip_dbi_unbind,
};

static int artinchip_dbi_host_attach(struct mipi_dbi_host *host,
				     struct mipi_dbi_device *device)
{
	struct artinchip_dbi *dbi = host_to_artinchip_dbi(host);

	dbi->device = device;

	DRM_DEBUG_DRIVER("%s, %d\n", __func__, __LINE__);

	return 0;
}

static int artinchip_dbi_host_detach(struct mipi_dbi_host *host,
					struct mipi_dbi_device *device)
{
	struct artinchip_dbi *dbi = host_to_artinchip_dbi(host);

	dbi->device = NULL;

	DRM_DEBUG_DRIVER("%s, %d\n", __func__, __LINE__);

	return 0;
}

static ssize_t artinchip_dbi_transfer(struct mipi_dbi_host *host,
				    const struct mipi_dbi_msg *msg)
{
	struct artinchip_dbi *dbi = host_to_artinchip_dbi(host);
	unsigned int i = 0;

	while (i < msg->len) {
		u8 command = msg->buf[i++];
		u8 num_parameters = msg->len - 1;
		const u8 *parameters = &msg->buf[i];

		if (num_parameters) {
			artinchip_dbi_send_cmd(dbi, command, parameters, num_parameters);
		} else {
			artinchip_dbi_send_cmd(dbi, command, 0, 0);
		}

		i += num_parameters;
	}

	return 0;
}

static const struct mipi_dbi_host_ops artinchip_dbi_host_ops = {
	.attach = artinchip_dbi_host_attach,
	.detach = artinchip_dbi_host_detach,
	.transfer = artinchip_dbi_transfer,
};

static int artinchip_dbi_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_dbi *dbi;
	struct resource *res;
	int ret;

	dbi = devm_kzalloc(&pdev->dev, sizeof(*dbi), GFP_KERNEL);
	if (!dbi)
		return -ENOMEM;

	dbi->dev = dev;
	dev_set_drvdata(dev, dbi);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	dbi->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(dbi->regs))
		return PTR_ERR(dbi->regs);

	dbi->mclk = devm_clk_get(dev, "dbi");
	if (IS_ERR(dbi->mclk)) {
		dev_err(dev, "Couldn't get dbi clock\n");
		return PTR_ERR(dbi->mclk);
	}

	dbi->sclk = devm_clk_get(dev, "sclk");
	if (IS_ERR(dbi->sclk)) {
		dev_err(dev, "Couldn't get sclk clock\n");
		return PTR_ERR(dbi->sclk);
	}

	dbi->pclk = devm_clk_get(dev, "pix");
	if (IS_ERR(dbi->pclk)) {
		dev_err(dev, "Couldn't get pix clock\n");
		return PTR_ERR(dbi->pclk);
	}

	dbi->reset = devm_reset_control_get(dev, "dbi");
	if (IS_ERR(dbi->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(dbi->reset);
	}

	/* Initialize the DSI host. */
	dbi->host.dev = dbi->dev;
	dbi->host.ops = &artinchip_dbi_host_ops;
	ret = mipi_dbi_host_register(&dbi->host);
	if (ret < 0)
		return ret;

	ret = component_add(&pdev->dev, &artinchip_dbi_component_ops);
	if (ret < 0) {
		dev_err(dev, "Failed to add dbi component: %d\n", ret);
		mipi_dbi_host_unregister(&dbi->host);
		return ret;
	}

	DRM_DEBUG_ATOMIC("ArtInChip DBI has been probe\n");

	return 0;
}

static int artinchip_dbi_remove(struct platform_device *pdev)
{
	struct artinchip_dbi *dbi = platform_get_drvdata(pdev);

	component_del(&pdev->dev, &artinchip_dbi_component_ops);
	mipi_dbi_host_unregister(&dbi->host);
	return 0;
}

static const struct of_device_id artinchip_dbi_dt_ids[] = {
	{.compatible = "artinchip,aic-dbi-v1.2"},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_dbi_dt_ids);

struct platform_driver artinchip_dbi_driver = {
	.probe = artinchip_dbi_probe,
	.remove = artinchip_dbi_remove,
	.driver = {
		   .name = "artinchip-dbi",
		   .of_match_table = of_match_ptr(artinchip_dbi_dt_ids),
	},
};
