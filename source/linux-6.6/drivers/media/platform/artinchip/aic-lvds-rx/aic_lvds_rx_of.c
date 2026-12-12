// SPDX-License-Identifier: GPL-2.0-only
/*
 * Device-tree parsing for the ArtInChip LVDS Rx controller.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/device.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/kstrtox.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/string.h>

#include "aic_lvds_rx.h"

static int read_data_mapping(struct device *dev,
			     struct device_node *np)
{
	const char *str;

	if (of_property_read_string(np, "data-mapping", &str))
		return LVDS_RX_VESA_24;

	if (strncmp(str, "jeida-18", sizeof("jeida-18")) == 0)
		return LVDS_RX_JEIDA_18;
	else if (strncmp(str, "jeida-24", sizeof("jeida-24")) == 0)
		return LVDS_RX_JEIDA_24;
	else if (strncmp(str, "vesa-24", sizeof("vesa-24")) == 0)
		return LVDS_RX_VESA_24;

	dev_err(dev, "Invalid data-mapping property: %s\n", str);
	return LVDS_RX_VESA_24;
}

/* Return the number N in a node name "<prefix>N" or "<prefix>@N".  When
 * @require_at is true, '@' is required and the name must end after the
 * digits.  The unit address is ignored, so "lvds-phy0@18818000" gives 0.
 */
static int node_name_index(const struct device_node *np,
			   const char *prefix, bool require_at)
{
	const char *name;
	char digits[8];
	size_t len;
	int index;

	if (!of_node_name_prefix(np, prefix))
		return -EINVAL;

	name = kbasename(np->full_name) + strlen(prefix);

	if (require_at) {
		if (*name != '@')
			return -EINVAL;
		name++;
	}

	len = strchrnul(name, '@') - name;
	if (!len || len >= sizeof(digits))
		return -EINVAL;

	memcpy(digits, name, len);
	digits[len] = '\0';

	if (kstrtoint(digits, 10, &index))
		return -EINVAL;

	return index;
}

/* Link number in a PHY node name ("lvds-phy<N>"). */
static int phy_name_index(const struct device_node *np)
{
	return node_name_index(np, "lvds-phy", false);
}

/* Link number of a PHY: the "lvds_phy<N>" alias or the "lvds-phy<N>"
 * node name.  When both exist, they must agree.
 */
static int phy_link_number(struct device_node *np)
{
	int alias_index = of_alias_get_id(np, "lvds_phy");
	int name_index = phy_name_index(np);

	if (alias_index >= 0 && name_index >= 0 && alias_index != name_index)
		return -EINVAL;

	return alias_index >= 0 ? alias_index : name_index;
}

/* Link number in a channel node name ("lvds-rx-channel@N"). */
static int channel_node_index(const struct device_node *np)
{
	return node_name_index(np, "lvds-rx-channel", true);
}

static int default_link_mode(int count)
{
	return count == 1 ? LVDS_RX_SINGLE_LINK : LVDS_RX_DUAL_LINK;
}

/* Number of links a link mode requires. */
static int link_count_for_mode(int mode)
{
	return mode == LVDS_RX_SINGLE_LINK ? 1 : LVDS_RX_MAX_CH;
}

/* "artinchip,data-channel" names, using the same names as the transmitter:
 *
 *	single-link			one link, one image
 *	single-link0 / single-link1	one link, one image
 *	single-link2 / double-link / double-screen
 *					two links, one image each
 *	dual-link			two links, one image split in half
 */
static int link_mode_from_data_channel(const char *name)
{
	static const struct {
		const char *name;
		int mode;
	} map[] = {
		{ "single-link",  LVDS_RX_SINGLE_LINK },
		{ "single-link0", LVDS_RX_SINGLE_LINK },
		{ "single-link1", LVDS_RX_SINGLE_LINK },
		{ "single-link2", LVDS_RX_DOUBLE_LINK },
		{ "double-link",  LVDS_RX_DOUBLE_LINK },
		{ "double-screen", LVDS_RX_DOUBLE_LINK },
		{ "dual-link",    LVDS_RX_DUAL_LINK },
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(map); i++)
		if (!strncmp(name, map[i].name, sizeof("double-screen")))
			return map[i].mode;

	return -EINVAL;
}

/* "artinchip,data-channel" is optional.  Without it, the link count
 * selects the mode: one link is single-link, two links are dual-link.
 * A known name must match the link count.  An unknown name or a mismatch
 * returns -EINVAL.
 */
static int read_link_mode(struct device *dev, int count)
{
	const char *name;
	int mode;

	if (of_property_read_string(dev->of_node, "artinchip,data-channel",
				    &name))
		return default_link_mode(count);

	mode = link_mode_from_data_channel(name);
	if (mode < 0)
		return dev_err_probe(dev, mode,
				     "Invalid artinchip,data-channel property: %s\n",
				     name);

	if (count != link_count_for_mode(mode))
		return dev_err_probe(dev, -EINVAL,
				     "artinchip,data-channel \"%s\" does not match %d link(s)\n",
				     name, count);

	return mode;
}

/* Number of available lvds-rx-channel children.  of_node_name_eq()
 * compares the node name without its unit address, so "@0" and "@1" both
 * match.
 */
static int get_channel_count(struct device_node *np)
{
	struct device_node *child;
	int count = 0;

	for_each_available_child_of_node(np, child)
		if (of_node_name_eq(child, "lvds-rx-channel"))
			count++;

	return count;
}

/* "artinchip,link-swap" may be a boolean or a u32 cell.  Any non-zero
 * value enables it; zero or absence disables it.
 */
static u32 read_link_swap(struct device_node *np)
{
	u32 val;

	if (!of_property_read_u32(np, "artinchip,link-swap", &val))
		return val ? 1 : 0;

	return of_property_present(np, "artinchip,link-swap") ? 1 : 0;
}

static int read_link_layout(struct device *dev, struct aic_lvds_rx *lvds)
{
	int count, mode, ret;

	count = get_channel_count(dev->of_node);
	if (count < 1 || count > LVDS_RX_MAX_CH) {
		dev_err(dev, "Need 1 to %d lvds-rx-channel children, got %d\n",
			LVDS_RX_MAX_CH, count);
		return -EINVAL;
	}

	ret = read_link_mode(dev, count);
	if (ret < 0)
		return ret;
	mode = ret;
	lvds->link_mode = mode;

	lvds->link_swap = read_link_swap(dev->of_node);
	if (lvds->link_swap && mode == LVDS_RX_SINGLE_LINK)
		dev_warn(dev, "artinchip,link-swap ignored in single-link mode\n");

	dev_info(dev, "link_mode: %s, link-swap: %s\n",
		 mode == LVDS_RX_SINGLE_LINK ? "SINGLE-LINK" :
		 mode == LVDS_RX_DOUBLE_LINK ? "DOUBLE-LINK" :
		 "DUAL-LINK", lvds->link_swap ? "on" : "off");

	return 0;
}

/* Read and validate the "reg" property of one lvds-rx-channel child. */
static int validate_channel_reg(struct device *dev,
				struct device_node *child,
				const struct aic_lvds_rx *lvds, u32 *ch)
{
	int idx;

	if (of_property_read_u32(child, "reg", ch)) {
		dev_err(dev, "%s: bad or missing 'reg'\n",
			of_node_full_name(child));
		return -EINVAL;
	}

	if (*ch >= LVDS_RX_MAX_CH) {
		dev_err(dev, "%s: bad 'reg' %u\n",
			of_node_full_name(child), *ch);
		return -EINVAL;
	}

	idx = channel_node_index(child);
	if (idx < 0 || idx != *ch) {
		dev_err(dev, "%s: node name and 'reg' disagree\n",
			of_node_full_name(child));
		return -EINVAL;
	}

	if (lvds->link[*ch].in_use) {
		dev_err(dev, "%s: duplicate 'reg' %u\n",
			of_node_full_name(child), *ch);
		return -EINVAL;
	}

	return 0;
}

/* Acquire the PHY of one link.  The PHY must name the same physical link
 * as "reg".  Missing or malformed "phys" is reported as a probe error.
 */
static int read_channel_phy(struct device *dev, struct device_node *child,
			    struct aic_lvds_rx *lvds, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	struct device_node *phy_np;
	int num;

	link->phy = devm_of_phy_get(dev, child, NULL);
	if (IS_ERR(link->phy))
		return dev_err_probe(dev, PTR_ERR(link->phy),
				     "%s: no PHY\n", of_node_full_name(child));

	phy_np = dev_of_node(&link->phy->dev);
	if (!phy_np) {
		dev_err(dev, "%s: PHY has no node\n",
			of_node_full_name(child));
		return -EINVAL;
	}

	num = phy_link_number(phy_np);
	if (num < 0) {
		dev_err(dev, "%s: PHY has no link number\n",
			of_node_full_name(child));
		return -EINVAL;
	}

	if (num != ch) {
		dev_err(dev, "%s: PHY %d does not match reg %u\n",
			of_node_full_name(child), num, ch);
		return -EINVAL;
	}

	return 0;
}

/* Read the per-link properties.  They have no controller-wide default. */
static void read_channel_props(struct device *dev, struct device_node *child,
			       struct aic_lvds_rx *lvds, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];

	link->mode = read_data_mapping(dev, child);

	if (of_property_read_u32(child, "clock-frequency", &link->pixclk))
		link->pixclk = 0;

	if (of_property_read_u32(child, "artinchip,pols", &link->pols))
		link->pols = 0;

	dev_info(dev, "ch%u: mode: %s, pixclk: %u, pols: 0x%02x\n", ch,
		 link->mode == LVDS_RX_VESA_24 ? "VESA-24" :
		 link->mode == LVDS_RX_JEIDA_24 ? "JEIDA-24" :
		 "JEIDA-18", link->pixclk, link->pols);
}

/* Reject a non-RX PHY and two links that share one PHY node. */
static int validate_link_phy(struct device *dev,
			     const struct aic_lvds_rx *lvds, u32 ch)
{
	struct phy *phy = lvds->link[ch].phy;
	struct device_node *phy_np = dev_of_node(&phy->dev);
	u32 other;

	if (of_device_is_compatible(phy_np, "artinchip,aic-lvds-phy-v1.0") &&
	    of_property_match_string(phy_np, "artinchip,direction", "rx") < 0) {
		dev_err(dev,
			"%s: PHY is not an RX PHY (artinchip,direction = \"rx\" required)\n",
			of_node_full_name(phy_np));
		return -EINVAL;
	}

	for (other = ch + 1; other < LVDS_RX_MAX_CH; other++) {
		if (!lvds->link[other].in_use)
			continue;

		if (lvds->link[other].phy == phy) {
			dev_err(dev, "Links %u and %u use the same PHY\n",
				ch, other);
			return -EINVAL;
		}
	}

	return 0;
}

static int validate_link_phys(struct device *dev,
			      const struct aic_lvds_rx *lvds)
{
	u32 ch;
	int ret;

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds->link[ch].in_use)
			continue;

		ret = validate_link_phy(dev, lvds, ch);
		if (ret)
			return ret;
	}

	return 0;
}

/* The two links carry one image split in half, so they must use the same
 * format and pixel clock; copy both from CH0.
 */
static void dual_link_merge(struct aic_lvds_rx *lvds)
{
	u32 ch;

	for (ch = 1; ch < LVDS_RX_MAX_CH; ch++)
		if (lvds->link[ch].in_use) {
			lvds->link[ch].mode = lvds->link[0].mode;
			lvds->link[ch].pixclk = lvds->link[0].pixclk;
		}
}

/*
 * Device tree of the LVDS Rx controller.
 *
 * Each physical link is one lvds-rx-channel@N child of the controller.
 * The controller node describes the link arrangement; the child nodes
 * describe the links.  At least one available child is required.
 *
 *	lvds_rx0: lvds-rx@18812000 {
 *		#address-cells = <1>;			// required
 *		#size-cells = <0>;			// required
 *		compatible = "artinchip,aic-lvds-rx-v1.0";	// required
 *		reg = <0x0 0x18812000 0x0 0x1000>;	// required
 *		clocks = <&cmu CLK_LVDS_RX>;		// required
 *		resets = <&rst RESET_LVDS_RX>;		// required
 *		interrupts-extended = <&plic0 118 IRQ_TYPE_LEVEL_HIGH>;
 *		clock-rate = <200000000>;		// controller clock
 *		pinctrl-names = "default";		// optional
 *		pinctrl-0 = <&lvds0_pins_a>, <&lvds1_pins_a>; // optional; not tied to link count
 *		artinchip,data-channel = "dual-link";	// optional
 *		artinchip,link-swap;			// optional
 *
 *		lvds-rx-channel@0 {
 *			reg = <0>;			// physical link
 *			phys = <&lvds_phy0>;		// required, must match reg
 *			data-mapping = "vesa-24";	// optional
 *			clock-frequency = <148500000>;	// optional
 *			artinchip,pols = <0x1f>;	// optional
 *		};
 *		lvds-rx-channel@1 {
 *			reg = <1>;			// physical link
 *			phys = <&lvds_phy1>;		// required, must match reg
 *		};
 *	};
 *
 *	artinchip,data-channel
 *		single-link / single-link0 / single-link1
 *			one link, one image
 *		single-link2 / double-link / double-screen
 *			two links, one image each
 *		dual-link
 *			two links, one image split in half
 *		Without it, one link is single-link and two links form one
 *		image split in half (dual-link).
 *
 *	artinchip,link-swap
 *		In double-link mode, video node 0 uses physical link 1 and
 *		video node 1 uses physical link 0.  Registers, PHY and pols
 *		stay with the physical link.  In dual-link mode it sets
 *		LVDS_RX_CTL_DUAL_LINK_SWAP.  A non-zero value or the boolean
 *		form enables it.  Single-link mode warns and ignores it.
 *		Without the property, the swap bit is clear; dual-link boards
 *		that relied on the old unconditional swap must set it.
 *
 *	data-mapping
 *		LVDS input format: vesa-24 (default), jeida-24 or jeida-18.
 *		Read from each lvds-rx-channel child; the controller node
 *		does not provide a default.
 *
 *	clock-frequency
 *		RX pixel clock in Hz, used to derive the PHY line clock for
 *		delay tuning.  Read from each child; the controller node does
 *		not provide a default.
 *
 *	artinchip,pols
 *		Per-link 5-bit polarity mask: bit 0..3 = D0..D3, bit 4 =
 *		clock; 1 inverts the lane.  Read from each child; absent
 *		means no inversion.  The controller node does not provide a
 *		default.  Polarity stays per physical link even in dual-link
 *		mode.
 *
 *	phys
 *		Each lvds-rx-channel@N must name exactly one PHY, and that
 *		PHY's /aliases "lvds_phy<N>" entry or node name "lvds-phy<N>"
 *		must equal reg.  The controller "phys" list is not used.
 *		A link with no child or no "phys" is rejected.
 *
 *	Duplicate PHY nodes
 *		Two links that resolve to the same PHY node are rejected.
 *
 * The PHY nodes carry "artinchip,direction = \"rx\"" and the optional
 * "artinchip,clk-dly-tune" table.
 */
int aic_lvds_rx_of_parse(struct device *dev, struct aic_lvds_rx *lvds)
{
	struct device_node *child;
	u32 ch;
	int ret;

	ret = read_link_layout(dev, lvds);
	if (ret)
		return ret;

	for_each_available_child_of_node(dev->of_node, child) {
		if (!of_node_name_eq(child, "lvds-rx-channel"))
			continue;

		ret = validate_channel_reg(dev, child, lvds, &ch);
		if (ret)
			goto err_put;

		ret = read_channel_phy(dev, child, lvds, ch);
		if (ret)
			goto err_put;

		read_channel_props(dev, child, lvds, ch);

		lvds->link[ch].in_use = true;
	}

	ret = validate_link_phys(dev, lvds);
	if (ret)
		return ret;

	if (lvds->link_mode == LVDS_RX_DUAL_LINK)
		dual_link_merge(lvds);

	return 0;

err_put:
	of_node_put(child);
	return ret;
}
