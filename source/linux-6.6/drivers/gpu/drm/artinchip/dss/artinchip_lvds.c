// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#include <linux/component.h>
#include <linux/mfd/syscon.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <linux/phy/phy.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include <linux/pinctrl/consumer.h>
#include <linux/sprintf.h>

#include <drm/drm_bridge.h>
#include <drm/drm_of.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_simple_kms_helper.h>

#include "artinchip_drm_drv.h"
#include "artinchip_lvds.h"

#define LVDS_MAX_PHY_NUM	2

struct lvds_option {
	unsigned int sync_ctrl;
	unsigned int link_swap;
	unsigned int lanes[2];
	unsigned int pols[2];
	unsigned int pctrl[2];
};

struct artinchip_lvds {
	struct device *dev;
	struct drm_connector connector;
	struct drm_encoder encoder;
	struct drm_panel *panel;

	unsigned int mode;
	unsigned int link_mode;
	struct lvds_option option;

	void __iomem *regs;
	struct regmap *syscfg;
	struct phy *phy[LVDS_MAX_PHY_NUM];
	union phy_configure_opts phy_opts[LVDS_MAX_PHY_NUM];
	unsigned int phy_num;

	unsigned int id;
	struct clk *mclk;
	struct clk *sclk;
	struct clk *pclk;
	struct reset_control *reset;
};

static inline struct artinchip_lvds *encoder_to_lvds(struct drm_encoder *encoder)
{
	return container_of(encoder, struct artinchip_lvds, encoder);
}

static inline struct artinchip_lvds *connector_to_lvds(struct drm_connector *connector)
{
	return container_of(connector, struct artinchip_lvds, connector);
}

static inline void lvds_lanes_config(struct artinchip_lvds *lvds, u32 *value)
{
	reg_write(lvds->regs + LVDS_0_LANES, value[0]);
	reg_write(lvds->regs + LVDS_1_LANES, value[1]);
}

static inline void lvds_pols_config(struct artinchip_lvds *lvds, u32 *value)
{
	reg_write(lvds->regs + LVDS_0_POL_CTL, value[0]);
	reg_write(lvds->regs + LVDS_1_POL_CTL, value[1]);
}

static inline void lvds_phy_config(struct artinchip_lvds *lvds, u32 *value)
{
	reg_write(lvds->regs + LVDS_0_PHY_CTL, value[0]);
	reg_write(lvds->regs + LVDS_1_PHY_CTL, value[1]);
}

static int artinchip_lvds_phy_start(struct artinchip_lvds *lvds, struct phy *phy,
			union phy_configure_opts *opts, unsigned int link_id)
{
	if (!phy || !opts)
		return 0;

	opts->lvds.polarity = lvds->option.pols[link_id];

	phy_init(phy);
	phy_set_mode_ext(phy, PHY_MODE_LVDS, lvds->mode);
	phy_configure(phy, opts);
	phy_power_on(phy);

	return 0;
}

static void artinchip_lvds_phy_stop(struct artinchip_lvds *lvds, struct phy *phy)
{
	if (!phy)
		return;

	phy_power_off(phy);
	phy_exit(phy);
}

static int artinchip_lvds_phy_setup(struct artinchip_lvds *lvds)
{
	int i, id;

	if (!lvds->phy_num || lvds->phy_num > LVDS_MAX_PHY_NUM)
		return -EINVAL;

	if (lvds->phy_num == 1) {
		id = (lvds->link_mode == LVDS_SINGLE_LINK0) ? 0 : 1;
		artinchip_lvds_phy_start(lvds, lvds->phy[0], &lvds->phy_opts[0], id);
	} else {
		for (i = 0; i < lvds->phy_num; i++)
			artinchip_lvds_phy_start(lvds, lvds->phy[i], &lvds->phy_opts[i], i);
	}

	return 0;
}

static void artinchip_lvds_phy_release(struct artinchip_lvds *lvds)
{
	int i;

	for (i = 0; i < lvds->phy_num; i++)
		artinchip_lvds_phy_stop(lvds, lvds->phy[i]);
}

static void artinchip_lvds_set_option(struct artinchip_lvds *lvds)
{
	struct lvds_option *option = &lvds->option;

	if (option->sync_ctrl)
		reg_set_bit(lvds->regs + LVDS_CTL, LVDS_CTL_SYNC_MODE_EN);
	else
		reg_clr_bit(lvds->regs + LVDS_CTL, LVDS_CTL_SYNC_MODE_EN);

	if (option->link_swap)
		reg_set_bit(lvds->regs + LVDS_CTL, LVDS_CTL_LINK_SWAP_EN);
	else
		reg_clr_bit(lvds->regs + LVDS_CTL, LVDS_CTL_LINK_SWAP_EN);

	lvds_lanes_config(lvds, option->lanes);

	if (!lvds->phy_num) {
		lvds_pols_config(lvds, option->pols);
		lvds_phy_config(lvds, option->pctrl);
	} else {
		artinchip_lvds_phy_setup(lvds);
	}
}

static void artinchip_lvds_select_phys(struct artinchip_lvds *lvds)
{
	u32 value = 0;
	int ret;

	if (lvds->id == 0)
		return;

	if (lvds->link_mode == LVDS_SINGLE_LINK0)
		value |= LVDS_PHY0_SEL;
	else if (lvds->link_mode == LVDS_SINGLE_LINK1)
		value |= LVDS_PHY1_SEL;
	else
		value |= (LVDS_PHY0_SEL | LVDS_PHY1_SEL);

	ret = regmap_write(lvds->syscfg, LVDS_PHYS_CTL, value);
	if (ret < 0)
		pr_err("failed to set SYSCFG LVDS CFG\n");
}

static int artinchip_lvds_splash_handover(struct drm_encoder *encoder)
{
	struct artinchip_lvds *lvds = encoder_to_lvds(encoder);
	int ret;

	ret = reset_control_deassert(lvds->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert LVDS reset\n");
		return ret;
	}

	ret = clk_prepare_enable(lvds->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable LVDS mclk\n");
		return ret;
	}

	return drm_panel_splash_handover(lvds->panel);
}

static void artinchip_lvds_encoder_enable(struct drm_encoder *encoder)
{
	struct artinchip_lvds *lvds = encoder_to_lvds(encoder);
	int ret;

	DRM_DEBUG_DRIVER("LVDS Encoder Enable\n");

	ret = reset_control_deassert(lvds->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert LVDS reset\n");
		return;
	}

	ret = clk_prepare_enable(lvds->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable LVDS mclk\n");
		reset_control_assert(lvds->reset);
		return;
	}

	pinctrl_pm_select_default_state(lvds->dev);

	DRM_DEBUG_ATOMIC("LVDS mode: %d, link mode: %d\n",
			 lvds->mode, lvds->link_mode);

	reg_set_bits(lvds->regs + LVDS_CTL,
		     LVDS_CTL_MODE_MASK,
		     LVDS_CTL_MODE(lvds->mode));
	reg_set_bits(lvds->regs + LVDS_CTL,
		     LVDS_CTL_LINK_MASK,
		     LVDS_CTL_LINK(lvds->link_mode));

	artinchip_lvds_select_phys(lvds);
	artinchip_lvds_set_option(lvds);

	reg_set_bit(lvds->regs + LVDS_CTL, LVDS_CTL_EN);

	if (lvds->panel) {
		drm_panel_prepare(lvds->panel);
		drm_panel_enable(lvds->panel);
	}
}

static void artinchip_lvds_encoder_disable(struct drm_encoder *encoder)
{
	struct artinchip_lvds *lvds = encoder_to_lvds(encoder);

	DRM_DEBUG_DRIVER("LVDS Encoder Disable\n");

	reg_clr_bit(lvds->regs + LVDS_CTL, LVDS_CTL_EN);

	artinchip_lvds_phy_release(lvds);

	if (lvds->panel) {
		drm_panel_disable(lvds->panel);
		drm_panel_unprepare(lvds->panel);
	}

	clk_disable_unprepare(lvds->mclk);
	reset_control_assert(lvds->reset);

	pinctrl_pm_select_sleep_state(lvds->dev);
}

static void
artinchip_lvds_atomic_mode_set(struct drm_encoder *encoder,
			       struct drm_crtc_state *crtc_state,
			       struct drm_connector_state *connector_state)
{
	struct artinchip_lvds *lvds = encoder_to_lvds(encoder);
	struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	unsigned long pixclk = mode->clock * 1000;
	unsigned long serial_clk = 0;

	if (lvds->link_mode != LVDS_DUAL_LINK)
		serial_clk = pixclk * 7;
	else
		serial_clk = pixclk * 3 + (pixclk >> 1); // * 3.5

	clk_set_rate(lvds->sclk, serial_clk);
	clk_set_rate(lvds->pclk, pixclk);

	DRM_DEBUG_ATOMIC("LVDS serial clk rate: %ld", serial_clk);
}

static const struct drm_encoder_helper_funcs artinchip_lvds_encoder_funcs = {
	.atomic_mode_set = artinchip_lvds_atomic_mode_set,
	.enable = artinchip_lvds_encoder_enable,
	.disable = artinchip_lvds_encoder_disable,
	.splash_handover = artinchip_lvds_splash_handover,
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
	struct artinchip_lvds *lvds = connector_to_lvds(connector);
	struct drm_panel *panel = lvds->panel;

	return drm_panel_get_modes(panel, connector);
}

static const struct drm_connector_helper_funcs artinchip_conn_helper_funcs = {
	.get_modes = artinchip_conn_get_modes,
};

static int artinchip_lvds_format_match(const char *str)
{
	if (strcmp(str, "jeida-18") == 0)
		return LVDS_JEIDA_18;
	else if (strcmp(str, "jeida-24") == 0)
		return LVDS_JEIDA_24;
	else if (strcmp(str, "vesa-24") == 0)
		return LVDS_VESA_24;

	pr_err("Invalid data-mapping properety: %s", str);
	return LVDS_VESA_24;
}

static int artinchip_lvds_link_match(const char *str)
{
	if (strcmp(str, "single-link0") == 0)
		return LVDS_SINGLE_LINK0;
	else if (strcmp(str, "single-link1") == 0)
		return LVDS_SINGLE_LINK1;
	else if (strcmp(str, "double-screen") == 0)
		return LVDS_DOUBLE_SCREEN;
	else if (strcmp(str, "dual-link") == 0)
		return LVDS_DUAL_LINK;

	pr_err("Invalid data-channel properety: %s", str);
	return LVDS_SINGLE_LINK0;
}

static void artinchip_lvds_get_option(struct device_node *np,
						const char *name, u32 *data)
{
	int i, ret;

	for (i = 0; i < 2; i++) {
		ret = of_property_read_u32_index(np, name, i, data + i);
		if (ret)
			*(data + i) = 0;
	}
}

static void artinchip_lvds_of_property_parse(struct device *dev)
{
	struct artinchip_lvds *lvds = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	struct lvds_option *option = &lvds->option;

	if (of_property_read_u32(np, "sync-ctrl", &option->sync_ctrl))
		option->sync_ctrl = 1;

	if (of_property_read_u32(np, "link-swap", &option->link_swap))
		option->link_swap = 0;

	artinchip_lvds_get_option(np, "pols", option->pols);
	artinchip_lvds_get_option(np, "pctrl", option->pctrl);
	artinchip_lvds_get_option(np, "lanes", option->lanes);
}

static int artinchip_lvds_bind(struct device *dev, struct device *master,
			      void *data)
{
	struct artinchip_lvds *lvds = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	struct drm_device *drm_dev = data;
	struct device_node *remote = NULL;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	struct drm_panel *panel;
	struct drm_bridge *bridge;
	const char *name;
	int ret;

	ret = drm_of_find_panel_or_bridge(dev->of_node, 1, 0, &panel, &bridge);
	if (ret) {
		DRM_DEV_ERROR(dev, "No panel found, LVDS output disabled\n");
		return ret;
	}

	lvds->dev = dev;
	lvds->panel = panel;
	remote = panel->dev->of_node;

	if (of_property_read_string(remote, "data-mapping", &name))
		lvds->mode = LVDS_VESA_24;
	else
		lvds->mode = artinchip_lvds_format_match(name);

	if (of_property_read_string(remote, "data-channel", &name))
		lvds->link_mode = LVDS_SINGLE_LINK0;
	else
		lvds->link_mode = artinchip_lvds_link_match(name);

	artinchip_lvds_of_property_parse(dev);

	encoder = &lvds->encoder;
	encoder->possible_crtcs = drm_of_find_possible_crtcs(drm_dev, np);
	if (encoder->possible_crtcs == 0)
		return -EPROBE_DEFER;

	ret = drm_simple_encoder_init(drm_dev, encoder, DRM_MODE_ENCODER_LVDS);
	if (ret < 0) {
		DRM_DEV_ERROR(dev,
			      "Failed to initialize LVDS encoder: %d\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &artinchip_lvds_encoder_funcs);

	connector = &lvds->connector;
	ret = drm_connector_init(drm_dev, connector,
					 &artinchip_connector_funcs,
					 DRM_MODE_CONNECTOR_LVDS);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to initialize LVDS connector\n");
		goto err_free_encoder;
	}

	drm_connector_helper_add(connector, &artinchip_conn_helper_funcs);

	ret = drm_connector_attach_encoder(connector, encoder);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to attach LVDS encoder\n");
		goto err_free_connector;
	}

	DRM_DEBUG_DRIVER("ArtInChip LVDS has been bound\n");

	return 0;

err_free_connector:
	drm_connector_cleanup(connector);
err_free_encoder:
	drm_encoder_cleanup(encoder);

	return ret;
}

static void artinchip_lvds_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_lvds *lvds = dev_get_drvdata(dev);

	DRM_ERROR("ArtInChip LVDS unbind\n");

	drm_connector_cleanup(&lvds->connector);
	drm_encoder_cleanup(&lvds->encoder);
}

static const struct component_ops artinchip_lvds_component_ops = {
	.bind = artinchip_lvds_bind,
	.unbind = artinchip_lvds_unbind,
};

static int artinchip_lvds_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_lvds *lvds;
	struct resource *res;
	struct phy *phy;
	int i, ret;

	lvds = devm_kzalloc(&pdev->dev, sizeof(*lvds), GFP_KERNEL);
	if (!lvds)
		return -ENOMEM;

	dev_set_drvdata(dev, lvds);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	lvds->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(lvds->regs))
		return PTR_ERR(lvds->regs);

	lvds->syscfg = syscon_regmap_lookup_by_phandle(dev->of_node, "aic,syscfg");
	if (IS_ERR(lvds->syscfg)) {
		dev_err(dev, "Missing aic,syscfg property\n");
		return PTR_ERR(lvds->syscfg);
	}

	lvds->id = of_alias_get_id(dev->of_node, "lvds");
	if (lvds->id < 0) {
		dev_err(dev, "Invalid platform device id: %d\n", lvds->id);
		return -EINVAL;
	}

	lvds->mclk = devm_clk_get(dev, "lvds");
	if (IS_ERR(lvds->mclk)) {
		dev_err(dev, "Couldn't get lvds clock\n");
		return PTR_ERR(lvds->mclk);
	}

	lvds->sclk = devm_clk_get(dev, "sclk");
	if (IS_ERR(lvds->sclk)) {
		dev_err(dev, "Couldn't get sclk clock\n");
		return PTR_ERR(lvds->sclk);
	}

	lvds->pclk = devm_clk_get(dev, "pix");
	if (IS_ERR(lvds->pclk)) {
		dev_err(dev, "Couldn't get pix clock\n");
		return PTR_ERR(lvds->pclk);
	}

	lvds->reset = devm_reset_control_get(dev, "lvds");
	if (IS_ERR(lvds->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(lvds->reset);
	}

	for (i = 0; i < LVDS_MAX_PHY_NUM; i++) {
		phy = devm_of_phy_get_by_index(dev, dev->of_node, i);
		if (IS_ERR(phy)) {
			if (PTR_ERR(phy) == -ENODEV)
				break;
			if (PTR_ERR(phy) != -EPROBE_DEFER)
				dev_err(dev, "Couldn't get LVDS PHY%d\n", i);
			return PTR_ERR(phy);
		}
		lvds->phy[i] = phy;
		lvds->phy_num++;
	}

	ret = component_add(&pdev->dev, &artinchip_lvds_component_ops);
	if (ret < 0) {
		dev_err(dev, "Failed to add LVDS component: %d\n", ret);
		return ret;
	}

	DRM_DEBUG_DRIVER("ArtInChip LVDS has been probed\n");
	return 0;
}

static int artinchip_lvds_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &artinchip_lvds_component_ops);
	return 0;
}

static ssize_t lvds_show(struct device *dev,
			 struct device_attribute *attr, char *buf)
{
	struct artinchip_lvds *lvds = dev_get_drvdata(dev);

	return sysfs_emit(buf,
			  "mode:0x%x\n"
			  "link_mode:0x%x\n"
			  "link_swap:0x%x\n"
			  "lanes:0x%x,0x%x\n"
			  "pols:0x%x,0x%x\n",
			  lvds->mode, lvds->link_mode,
			  lvds->option.link_swap,
			  lvds->option.lanes[0], lvds->option.lanes[1],
			  lvds->option.pols[0], lvds->option.pols[1]);
}

static ssize_t lvds_store(struct device *dev,
			  struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct artinchip_lvds *lvds = dev_get_drvdata(dev);
	unsigned int mode, link_mode, link_swap, lanes0, lanes1, pols0, pols1;

	if (sscanf(buf, "%x %x %x %x %x %x %x",
		   &mode, &link_mode, &link_swap, &lanes0, &lanes1,
		   &pols0, &pols1) != 7)
		return -EINVAL;

	if (link_swap > 1 || mode > LVDS_JEIDA_18 ||
	    link_mode > LVDS_DUAL_LINK)
		return -EINVAL;

	lvds->mode             = mode;
	lvds->link_mode        = link_mode;
	lvds->option.link_swap = link_swap;
	lvds->option.lanes[0]  = lanes0;
	lvds->option.lanes[1]  = lanes1;
	lvds->option.pols[0]   = pols0;
	lvds->option.pols[1]   = pols1;

	return count;
}
static DEVICE_ATTR_RW(lvds);

static struct attribute *lvds_attrs[] = {
	&dev_attr_lvds.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lvds);

static const struct of_device_id artinchip_lvds_dt_ids[] = {
	{.compatible = "artinchip,aic-lvds-v2.0"},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_lvds_dt_ids);

struct platform_driver artinchip_lvds_driver = {
	.probe = artinchip_lvds_probe,
	.remove = artinchip_lvds_remove,
	.driver = {
		   .name = "artinchip-lvds",
		   .of_match_table = of_match_ptr(artinchip_lvds_dt_ids),
		   .dev_groups = lvds_groups,
	},
};
