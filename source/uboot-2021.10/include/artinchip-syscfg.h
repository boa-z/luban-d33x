/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * ArtInChip syscfg accessors
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#ifndef __ARTINCHIP_SYSCFG_H__
#define __ARTINCHIP_SYSCFG_H__

#include <linux/types.h>

u32 syscfg_readl(u32 offset);
int syscfg_writel(u32 offset, u32 value);

#endif /* __ARTINCHIP_SYSCFG_H__ */
