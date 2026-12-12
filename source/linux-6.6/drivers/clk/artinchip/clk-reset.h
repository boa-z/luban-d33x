/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) 2023 ArtInChip Inc.
 */

#ifndef __MACH_AIC_RESET_H
#define __MACH_AIC_CLK_H

#include <linux/reset-controller.h>

struct aic_reset_signal {
	unsigned int offset;
	unsigned int bit;
};

struct aic_reset_variant {
	const struct aic_reset_signal *signals;
	u32 signals_num;
};

struct aic_reset {
	struct reset_controller_dev rcdev;
	void __iomem	*reg_base0;
	void __iomem	*reg_base1;
	const struct aic_reset_signal *signals;
	unsigned int cz_rst_id;
};
void aic_reset_init(void);
extern const struct aic_reset_variant aic_reset_data;

#endif
