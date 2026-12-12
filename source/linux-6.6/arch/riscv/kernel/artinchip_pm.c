// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2024, ArtInChip Co., Ltd
 * Author: dwj <weijie.ding@artinchip.com>
 */

#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/regmap.h>
#include <linux/suspend.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/genalloc.h>
#include <linux/set_memory.h>
#include <linux/cacheflush.h>
#include <asm/tlbflush.h>
#include <asm/suspend.h>
#include <asm/sbi.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <asm/cpuidle.h>
#include <asm/sbi.h>
#include <asm/smp.h>
#include <asm/suspend.h>

static int sbi_suspend_finisher(unsigned long suspend_type,
				unsigned long resume_addr,
				unsigned long opaque)
{
	struct sbiret ret;

	ret = sbi_ecall(SBI_EXT_HSM, SBI_EXT_HSM_HART_SUSPEND,
			suspend_type, resume_addr, opaque, 0, 0, 0);

	return (ret.error) ? sbi_err_map_linux_errno(ret.error) : 0;
}

static int aic_pm_valid(suspend_state_t state)
{
	return state == PM_SUSPEND_STANDBY || state == PM_SUSPEND_MEM;
}

static int aic_pm_state_enter(suspend_state_t state)
{
	unsigned long suspend_type;

	if (state == PM_SUSPEND_STANDBY)
		suspend_type = SBI_HSM_SUSPEND_RET_PLATFORM;
	else
		suspend_type = SBI_HSM_SUSPEND_NON_RET_PLATFORM;

	cpu_suspend(suspend_type, sbi_suspend_finisher);

	return 0;
}

static const struct platform_suspend_ops aic_pm_ops = {
	.valid	= aic_pm_valid,
	.enter	= aic_pm_state_enter,
};

static int __init aic_suspend_init(void)
{
	suspend_set_ops(&aic_pm_ops);

	return 0;
}

subsys_initcall(aic_suspend_init);

