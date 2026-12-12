// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */

#include <linux/component.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/sprintf.h>
#include <linux/pinctrl/consumer.h>

#include <drm/drm_bridge.h>
#include <drm/drm_of.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_simple_kms_helper.h>

#include "artinchip_drm_drv.h"
#include "artinchip_rgb.h"
#include <dt-bindings/display/artinchip,aic-disp.h>

struct rgb_option {
	unsigned int clock_phase;
	unsigned int data_order;
	bool data_mirror;
};

struct artinchip_rgb {
	struct device *dev;
	struct drm_connector connector;
	struct drm_encoder encoder;
	struct drm_panel *panel;

	struct rgb_option option;
	unsigned int mode;
	unsigned int format;

	void __iomem *regs;
	struct clk *mclk;
	struct clk *sclk;
	struct clk *pclk;
	struct reset_control *reset;
};

static inline struct artinchip_rgb *encoder_to_rgb(struct drm_encoder *encoder)
{
	return container_of(encoder, struct artinchip_rgb, encoder);
}

static inline struct artinchip_rgb *connector_to_rgb(struct drm_connector *connector)
{
	return container_of(connector, struct artinchip_rgb, connector);
}

static void artinchip_rgb_set_option(struct artinchip_rgb *rgb)
{
	struct rgb_option *option = &rgb->option;

	reg_set_bits(rgb->regs + RGB_LCD_CTL,
		     RGB_LCD_CTL_MODE_MASK,
		     RGB_LCD_CTL_MODE(rgb->mode));

	switch (rgb->mode) {
	case PRGB:
		reg_set_bits(rgb->regs + RGB_LCD_CTL,
			     RGB_LCD_CTL_PRGB_MODE_MASK,
			     RGB_LCD_CTL_PRGB_MODE(rgb->format));
		break;
	case SRGB:
		if (rgb->format)
			reg_set_bit(rgb->regs + RGB_LCD_CTL,
				    RGB_LCD_CTL_SRGB_MODE);
		break;
	default:
		DRM_ERROR("RGB Mode error\n");
		break;
	}

	if (option->data_mirror)
		reg_set_bits(rgb->regs + RGB_DATA_SEQ_SEL,
			     RGB_DATA_OUT_SEL_MASK, RGB_DATA_OUT_SEL(7));
	else
		reg_clr_bits(rgb->regs + RGB_DATA_SEQ_SEL,
			     RGB_DATA_OUT_SEL_MASK);

	reg_write(rgb->regs + RGB_DATA_SEL, option->data_order);

	reg_set_bits(rgb->regs + RGB_CLK_CTL,
		     CKO_PHASE_SEL_MASK,
		     CKO_PHASE_SEL(option->clock_phase));
}

static int artinchip_rgb_splash_handover(struct drm_encoder *encoder)
{
	struct artinchip_rgb *rgb = encoder_to_rgb(encoder);
	int ret;

	ret = reset_control_deassert(rgb->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert RGB reset\n");
		return ret;
	}

	ret = clk_prepare_enable(rgb->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable RGB mclk\n");
		return ret;
	}

	return drm_panel_splash_handover(rgb->panel);
}

static void artinchip_rgb_encoder_enable(struct drm_encoder *encoder)
{
	struct artinchip_rgb *rgb = encoder_to_rgb(encoder);
	int ret;

	DRM_DEBUG_DRIVER("RGB Encoder Enable\n");

	ret = reset_control_deassert(rgb->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert RGB reset\n");
		return;
	}

	ret = clk_prepare_enable(rgb->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable RGB mclk\n");
		reset_control_assert(rgb->reset);
		return;
	}

	pinctrl_pm_select_default_state(rgb->dev);

	artinchip_rgb_set_option(rgb);

	reg_set_bit(rgb->regs + RGB_LCD_CTL, RGB_LCD_CTL_EN);

	if (rgb->panel) {
		drm_panel_prepare(rgb->panel);
		drm_panel_enable(rgb->panel);
	}
}

static void artinchip_rgb_encoder_disable(struct drm_encoder *encoder)
{
	struct artinchip_rgb *rgb = encoder_to_rgb(encoder);

	DRM_DEBUG_DRIVER("RGB Encoder Disable\n");

	reg_clr_bit(rgb->regs + RGB_LCD_CTL, RGB_LCD_CTL_EN);

	if (rgb->panel) {
		drm_panel_disable(rgb->panel);
		drm_panel_unprepare(rgb->panel);
	}

	clk_disable_unprepare(rgb->mclk);
	reset_control_assert(rgb->reset);

	pinctrl_pm_select_sleep_state(rgb->dev);
}

static void
artinchip_rgb_atomic_mode_set(struct drm_encoder *encoder,
			      struct drm_crtc_state *crtc_state,
			      struct drm_connector_state *connector_state)
{
	struct artinchip_rgb *rgb = encoder_to_rgb(encoder);
	struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	unsigned long pixclk = mode->clock * 1000;
	unsigned long serial_clk = 0;

	if (rgb->mode == PRGB)
		serial_clk = pixclk * 2;
	else if (rgb->mode == SRGB)
		serial_clk = pixclk * 6;

	clk_set_rate(rgb->sclk, serial_clk);
	clk_set_rate(rgb->pclk, pixclk);

	DRM_DEBUG_ATOMIC("RGB serial clk rate: %ld", serial_clk);
}

static const struct drm_encoder_helper_funcs artinchip_rgb_encoder_funcs = {
	.atomic_mode_set = artinchip_rgb_atomic_mode_set,
	.enable = artinchip_rgb_encoder_enable,
	.disable = artinchip_rgb_encoder_disable,
	.splash_handover = artinchip_rgb_splash_handover,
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
	struct artinchip_rgb *rgb = connector_to_rgb(connector);
	struct drm_panel *panel = rgb->panel;

	return drm_panel_get_modes(panel, connector);
}

static const struct drm_connector_helper_funcs artinchip_conn_helper_funcs = {
	.get_modes	= artinchip_conn_get_modes,
};

static int artinchip_rgb_bind(struct device *dev, struct device *master,
				  void *data)
{
	struct artinchip_rgb *rgb = dev_get_drvdata(dev);
	struct rgb_option *option = &rgb->option;
	struct device_node *np = dev->of_node;
	struct drm_device *drm_dev = data;
	struct device_node *remote = NULL;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	struct drm_panel *panel;
	struct drm_bridge *bridge;
	int ret;

	ret = drm_of_find_panel_or_bridge(dev->of_node, 1, 0, &panel, &bridge);
	if (ret) {
		DRM_DEV_ERROR(dev, "No panel found %d\n", ret);
		return ret;
	}

	rgb->dev = dev;
	rgb->panel = panel;
	remote = panel->dev->of_node;

	if (of_property_read_u32(remote, "rgb-mode", &rgb->mode))
		rgb->mode = PRGB;

	if (of_property_read_u32(remote, "interface-format", &rgb->format))
		rgb->format = PRGB_24BIT;

	if (of_property_read_u32(remote, "data-order", &option->data_order))
		option->data_order = RGB;

	if (of_property_read_u32(remote, "clock-phase", &option->clock_phase))
		option->clock_phase = DEGREE_0;

	option->data_mirror = of_property_read_bool(remote, "data-mirror");

	encoder = &rgb->encoder;
	encoder->possible_crtcs = drm_of_find_possible_crtcs(drm_dev, np);

	DRM_DEBUG_DRIVER("RGB find possible_crtcs: %d\n", encoder->possible_crtcs);

	ret = drm_simple_encoder_init(drm_dev, encoder, DRM_MODE_ENCODER_DPI);
	if (ret < 0) {
		DRM_DEV_ERROR(dev, "Failed to initialize encoder: %d\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &artinchip_rgb_encoder_funcs);

	connector = &rgb->connector;
	ret = drm_connector_init(drm_dev, connector,
					 &artinchip_connector_funcs,
					 DRM_MODE_CONNECTOR_DPI);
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

	return 0;
}

static void artinchip_rgb_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_rgb *rgb = dev_get_drvdata(dev);

	DRM_ERROR("ArtInChip RGB unbind\n");

	drm_connector_cleanup(&rgb->connector);
	drm_encoder_cleanup(&rgb->encoder);
}

static const struct component_ops artinchip_rgb_component_ops = {
	.bind = artinchip_rgb_bind,
	.unbind = artinchip_rgb_unbind,
};

static int artinchip_rgb_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_rgb *rgb;
	struct resource *res;
	int ret;

	rgb = devm_kzalloc(&pdev->dev, sizeof(*rgb), GFP_KERNEL);
	if (!rgb)
		return -ENOMEM;

	dev_set_drvdata(dev, rgb);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	rgb->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(rgb->regs))
		return PTR_ERR(rgb->regs);

	rgb->mclk = devm_clk_get(dev, "rgb");
	if (IS_ERR(rgb->mclk)) {
		dev_err(dev, "Couldn't get rgb clock\n");
		return PTR_ERR(rgb->mclk);
	}

	rgb->sclk = devm_clk_get(dev, "sclk");
	if (IS_ERR(rgb->sclk)) {
		dev_err(dev, "Couldn't get sclk clock\n");
		return PTR_ERR(rgb->sclk);
	}

	rgb->pclk = devm_clk_get(dev, "pix");
	if (IS_ERR(rgb->pclk)) {
		dev_err(dev, "Couldn't get pix clock\n");
		return PTR_ERR(rgb->pclk);
	}

	rgb->reset = devm_reset_control_get(dev, "rgb");
	if (IS_ERR(rgb->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(rgb->reset);
	}

	ret = component_add(&pdev->dev, &artinchip_rgb_component_ops);
	if (ret < 0) {
		dev_err(dev, "Failed to add rgb component: %d\n", ret);
		return ret;
	}

	return 0;
}

static int artinchip_rgb_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &artinchip_rgb_component_ops);
	return 0;
}

static ssize_t rgb_show(struct device *dev,
			struct device_attribute *attr, char *buf)
{
	struct artinchip_rgb *rgb = dev_get_drvdata(dev);

	return sysfs_emit(buf,
			  "format:0x%x\n"
			  "clock_phase:0x%x\n"
			  "data_order:0x%08x\n"
			  "data_mirror:0x%x\n",
			  rgb->format, rgb->option.clock_phase,
			  rgb->option.data_order, rgb->option.data_mirror);
}

static ssize_t rgb_store(struct device *dev,
			 struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct artinchip_rgb *rgb = dev_get_drvdata(dev);
	unsigned int format, clock_phase, data_order, data_mirror;

	if (sscanf(buf, "%x %x %x %x", &format, &clock_phase,
		   &data_order, &data_mirror) != 4)
		return -EINVAL;

	if (format > PRGB_16BIT_HD || clock_phase > CKO_PHASE_SEL_270 ||
	    data_mirror > 1)
		return -EINVAL;

	rgb->format = format;
	rgb->option.clock_phase = clock_phase;
	rgb->option.data_order = data_order;
	rgb->option.data_mirror = data_mirror;

	return count;
}
static DEVICE_ATTR_RW(rgb);

static struct attribute *rgb_attrs[] = {
	&dev_attr_rgb.attr,
	NULL,
};
ATTRIBUTE_GROUPS(rgb);

static const struct of_device_id artinchip_rgb_dt_ids[] = {
	{.compatible = "artinchip,aic-rgb-v1.2"},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_rgb_dt_ids);

struct platform_driver artinchip_rgb_driver = {
	.probe = artinchip_rgb_probe,
	.remove = artinchip_rgb_remove,
	.driver = {
		   .name = "artinchip-rgb",
		   .of_match_table = of_match_ptr(artinchip_rgb_dt_ids),
		   .dev_groups = rgb_groups,
	},
};
