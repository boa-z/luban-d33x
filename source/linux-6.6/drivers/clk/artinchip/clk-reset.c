// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/of_device.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/reset-controller.h>
#include <linux/io.h>
#include "clk-reset.h"
#include <linux/reset.h>
#include <linux/delay.h>

#if defined (CONFIG_CLK_ARTINCHIP_V34)
#include <dt-bindings/reset/artinchip,aic-reset-v34.h>
#elif defined (CONFIG_CLK_ARTINCHIP_V30) || defined (CONFIG_CLK_ARTINCHIP_V31)
#include <dt-bindings/reset/artinchip,aic-reset-v30.h>
#endif

/*
 * RESET_DDR also needs the REG_WR_CFG write-authorization
 * sequence before its reset bit can be toggled.
 */
#if defined(CONFIG_CLK_ARTINCHIP_V30) || defined(CONFIG_CLK_ARTINCHIP_V31)
#define AIC_CMU_RST_AUTH_NUM	(RESET_AUTH_NUM + 1)	/* 5: +RESET_DDR */
#else
#define AIC_CMU_RST_AUTH_NUM	RESET_AUTH_NUM
#endif

static struct aic_reset *to_aic_reset(struct reset_controller_dev *rcdev)
{
	return container_of(rcdev, struct aic_reset, rcdev);
}

/* true if @id belongs to the cross-zone (PRCM) reset domain */
static inline bool aic_reset_is_cross_zone(struct aic_reset *aicreset, u32 id)
{
#ifdef CONFIG_CLK_ARTINCHIP_V31
	/* only ids EMAC2/MCAN1 (103/104) sit above cz_rst_id but
	 * still belong to the CMU domain
	 */
	return (id >= aicreset->cz_rst_id) && (id < RESET_R_END);
#else
	return id >= aicreset->cz_rst_id;
#endif
}

#ifdef CONFIG_CLK_ARTINCHIP_V3x
static int aic_reset_request_write(void __iomem *base, unsigned int offset)
{
	u32 val;

	val = (0xA1C << 20) | offset;
	writel(val, base + 0xFE8);

	udelay(100);

	val = readl(base + 0xFE8);
	if (!(val & BIT(16))) {
		pr_err("%s: request write authorize failed (offset 0x%x)\n",
		       __func__, offset);
		return -EIO;
	}

	return 0;
}
#endif

static int aic_reset_set(struct reset_controller_dev *rcdev,
		u32 id, bool assert)
{
	unsigned int value;
	int ret;
	struct aic_reset *aicreset = to_aic_reset(rcdev);
	bool cz = aic_reset_is_cross_zone(aicreset, id);

	if (!cz)
		value = readl(aicreset->reg_base0 + aicreset->signals[id].offset);
	else
		value = readl(aicreset->reg_base1 + aicreset->signals[id].offset);

	if (assert == true)
		value &= ~aicreset->signals[id].bit;
	else
		value |= aicreset->signals[id].bit;

	if (!cz) {
#ifdef CONFIG_CLK_ARTINCHIP_V3x
		if (id < AIC_CMU_RST_AUTH_NUM) {
			ret = aic_reset_request_write(aicreset->reg_base0,
					aicreset->signals[id].offset);
			if (ret)
				return ret;
		}
#endif
		writel(value, aicreset->reg_base0 + aicreset->signals[id].offset);
	} else {
#ifdef RST_CROSS_ZONE
		if (id < RESET_R_AUTH_NUM) {
			ret = aic_reset_request_write(aicreset->reg_base1,
					aicreset->signals[id].offset);
			if (ret)
				return ret;
		}
#endif
		writel(value, aicreset->reg_base1 + aicreset->signals[id].offset);
	}

	return 0;
}

static int aic_reset_assert(struct reset_controller_dev *rcdev, unsigned long id)
{
	return aic_reset_set(rcdev, id, true);
}

static int aic_reset_deassert(struct reset_controller_dev *rcdev, unsigned long id)
{
	return aic_reset_set(rcdev, id, false);
}

static int aic_reset_status(struct reset_controller_dev *rcdev, unsigned long id)
{
	unsigned int value;
	struct aic_reset *aicreset = to_aic_reset(rcdev);

	if (!aic_reset_is_cross_zone(aicreset, id))
		value = readl(aicreset->reg_base0 + aicreset->signals[id].offset);
	else
		value = readl(aicreset->reg_base1 + aicreset->signals[id].offset);

	/* MOD_RSTN (bit24): 0 = in reset, 1 = released */
	return !(value & BIT(24));
}

static const struct reset_control_ops aic_rst_ops = {
	.assert   = aic_reset_assert,
	.deassert = aic_reset_deassert,
	.status = aic_reset_status,
};

static const struct of_device_id aic_reset_dt_ids[] = {
	{ .compatible = "artinchip,aic-reset-v3.0", .data = &aic_reset_data},
	{ .compatible = "artinchip,aic-reset-v3.1", .data = &aic_reset_data},
	{ .compatible = "artinchip,aic-reset-v3.4", .data = &aic_reset_data},
	{ /* sentinel */ },
};

void __init aic_reset_init(void)
{
	const struct aic_reset_variant *variant;
	const struct of_device_id *match;
	struct aic_reset *aicreset;
	struct device_node *np;
	int ret;
	u32 val;

	np = of_find_node_by_name(NULL, "reset");

	if (!np) {
		pr_err("%s(%d): of node is not exist!\n", __func__, __LINE__);
		return;
	}

	/* the hardware corresponding to fwnode has been initialized */
	fwnode_dev_initialized(&np->fwnode, true);

	match = of_match_node(aic_reset_dt_ids, np);
	if (WARN_ON(!match))
		return;

	variant = match->data;

	aicreset = kzalloc(sizeof(*aicreset), GFP_KERNEL);
	if (!aicreset)
		return;

	aicreset->reg_base0 = of_iomap(np, 0);
	if (!aicreset->reg_base0) {
		pr_err("%s: could not map reset region\n", __func__);
		return;
	}

	ret = of_property_read_u32(np, "aic,cross-zone", &val);
	if (!ret) {
		aicreset->cz_rst_id = val;
		aicreset->reg_base1 = of_iomap(np, 1);
		if (!aicreset->reg_base1) {
			pr_err("%s: could not map reset region\n", __func__);
			return;
	}
	} else {
		aicreset->cz_rst_id = RESET_NUMBER;
	}

	aicreset->signals = variant->signals;
	aicreset->rcdev.owner     = THIS_MODULE;
	aicreset->rcdev.nr_resets = variant->signals_num;
	aicreset->rcdev.ops       = &aic_rst_ops;
	aicreset->rcdev.of_node   = np;

	reset_controller_register(&aicreset->rcdev);

	return;
}
