/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Device-tree parsing for the ArtInChip LVDS Rx controller.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _ARTINCHIP_LVDS_RX_OF_H_
#define _ARTINCHIP_LVDS_RX_OF_H_

#include <linux/stddef.h>
#include <linux/types.h>

struct device;
struct aic_lvds_rx;

/*
 * One register block per LVDS link.  In dual-link mode two links carry one
 * capture path, but the register blocks stay per link.
 */
#define LVDS_RX_MAX_CH		2

/* LVDS input format (link->mode) */
enum lvds_rx_mode {
	LVDS_RX_VESA_24  = 0x0,
	LVDS_RX_JEIDA_24 = 0x1,
	LVDS_RX_JEIDA_18 = 0x2
};

enum lvds_rx_link_mode {
	LVDS_RX_SINGLE_LINK = 0x0,	/* one link, one image */
	LVDS_RX_DOUBLE_LINK = 0x1,	/* two links, one image each */
	LVDS_RX_DUAL_LINK   = 0x2	/* two links, one image split in half */
};

int aic_lvds_rx_of_parse(struct device *dev, struct aic_lvds_rx *lvds);

#endif /* _ARTINCHIP_LVDS_RX_OF_H_ */
