/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2020 Western Digital Corporation or its affiliates.
 *
 * Authors:
 *   Anup Patel <anup.patel@wdc.com>
 */
#include <libfdt.h>
#include <platform_override.h>
#include <sbi_utils/fdt/fdt_helper.h>
#include <sbi_utils/fdt/fdt_fixup.h>
#include <sbi/sbi_hsm.h>
#include <sbi/sbi_console.h>
#include <sbi/riscv_asm.h>
#include <sbi/sbi_timer.h>
#include <sbi/sbi_string.h>
#include <sbi/sbi_ipi.h>
#include <sbi/sbi_error.h>
#include <sbi/sbi_ecall_interface.h>
#include <sbi/riscv_io.h>
#include <thead_c9xx.h>

extern void thead_plic_restore(void);
extern void artinchip_suspend();
extern void artinchip_resume();
extern void _start_warm(void);
extern u32 artinchip_resume_size;
static u64 wakeup_address_reg = 0;
static u64 cpu_status_reg = 0;
static u8 needs_l2_flush = 0;
#define RTC_BASE			0x09030000
#define RTC_WR_KEY_REG			0x090300FC
#define RTC_BAK_CPU_ENTRY_REG		0x09030110

#define CMU_BASE			0x18020000
#define CMU_CPU0_OFS			0x0180
#define CMU_CPU0_REG			(CMU_BASE + CMU_CPU0_OFS)
#define CMU_WR_CFG_REG			(CMU_BASE + 0x0FE8)
#define CMU_WR_KEY			(0xA1C << 20)
#define CPU_SRC_SEL_MASK		(0x3 << 12)

static int artinchip_light_suspend(void)
{
	unsigned long saved_mie;
	u32 val;

	/* Keep CPU on the 24M XTAL; bus and PLLs stay as-is. */
	val = readl((void *)CMU_CPU0_REG);
	val &= ~CPU_SRC_SEL_MASK;
	writel(CMU_WR_KEY | CMU_CPU0_OFS, (void *)CMU_WR_CFG_REG);
	sbi_timer_udelay(100);
	if (!(readl((void *)CMU_WR_CFG_REG) & (1 << 16))) {
		sbi_printf("light: CMU write auth failed\n");
		return 0;
	}
	writel(val, (void *)CMU_CPU0_REG);
	mb();

	saved_mie = csr_read(CSR_MIE);
	csr_write(CSR_MIE, MIP_SEIP);
	/* C907 WFI only wakes with MSTATUS.MIE set. */
	csr_set(CSR_MSTATUS, MSTATUS_MIE);
	wfi();
	csr_clear(CSR_MSTATUS, MSTATUS_MIE);
	csr_write(CSR_MIE, saved_mie);

	return 0;
}

static u64 sifive_fu540_tlbr_flush_limit(const struct fdt_match *match)
{
	/*
	 * The sfence.vma by virtual address does not work on
	 * SiFive FU540 so we return remote TLB flush limit as zero.
	 */
	return 0;
}

static int artinchip_hart_suspend(u32 suspend_type)
{
	u32 resume_entry;

	if (suspend_type == SBI_HSM_SUSPEND_RET_PLATFORM)
		return artinchip_light_suspend();

	resume_entry = (u32)((u64)&_start_warm);
	sbi_printf("resume_entry: 0x%08x\n", resume_entry);
	writeb(0xAC, (void *)RTC_WR_KEY_REG);

	/* save resume_entry for RTC bak */
	writeb((resume_entry >> 24) & 0xFF, (void *)RTC_BAK_CPU_ENTRY_REG);
	writeb((resume_entry >> 16) & 0xFF, (void *)(RTC_BAK_CPU_ENTRY_REG + 0x4));
	writeb((resume_entry >> 8) & 0xFF, (void *)(RTC_BAK_CPU_ENTRY_REG + 0x8));
	writeb(resume_entry & 0xFF, (void *)(RTC_BAK_CPU_ENTRY_REG + 0xC));

	writeb(0, (void *)RTC_WR_KEY_REG);
	writel(1, (void *)cpu_status_reg);
	/* disable interrupt */
	csr_clear(CSR_MSTATUS, 0xA);
	csr_write(CSR_MIE, 0);
	/* disable data prefetch */
	csr_clear(0x7C5, 0x4);	//MHINT
	RISCV_FENCE_I;
	__asm__ __volatile__("dcache.call" ::: "memory");
	__asm__ __volatile__("dcache.iall" ::: "memory");
	RISCV_FENCE_I;
	/* disable dcache */
	csr_clear(0x7C1, 0x2);	//MHCR
	/* disable MSMPR */
	csr_write(0x7F3, 0);		//MSMPR
	mb();
	if (needs_l2_flush) {
		writel(0, (void *)0x27fff300);		/* L2DECR: disable (auto flush) */
		while (readl((void *)0x27fff008) & 0x3) {}	/* L2SR: flush done? */
		while (readl((void *)0x27fff308) & 0x3) {}	/* L2DESR: disable done? */
	}
	wfi();

	return 0;
}

static void artinchip_hart_resume(void)
{
	/* clear resume code address to PRCM */
	writel(0, (void *)wakeup_address_reg);
	writel(0, (void *)cpu_status_reg);
	csr_write(0x7F3, 1);		//MSMPR

	thead_plic_restore();
}

static int artinchip_hart_start(u32 hartid, ulong saddr)
{
	sbi_dprintf("%s(%d): hartID: %u, addr: 0x%lx\n", __func__, __LINE__, hartid, saddr);

	sbi_timer_mdelay(2);
	writel(saddr, (void *)0x18020194);
	//request authorization to write to CPU1 register
	writel(0xA1C00190, (void *)0x18020FE8);
	writel(0, (void *)0x18020190);
	writel(0xA1C00190, (void *)0x18020FE8);
	//release CPU1. any write operation to CMU will clear authorization status
	writel(0x01010000, (void *)0x18020190);

	return 0;
}

static int artinchip_hart_stop(void)
{
	sbi_dprintf("%s(%d): %u\n", __func__, __LINE__, current_hartid());

	csr_clear(CSR_MSTATUS, 0xA);
	csr_write(CSR_MIE, 0);
	csr_clear(0x7C5, 0x4);	//MHINT
	csr_set(0x7C2, 0x22);	//MCOR
	csr_set(0x7C2, 0x12);	//MCOR
	csr_clear(0x7C1, 0x2);	//MHCR
	csr_write(0x7F3, 0);		//MSMPR
	__asm__ __volatile__("fence iorw, iorw" ::: "memory");
	wfi();

	return 0;
}

static const struct sbi_hsm_device artinchip_hsm_device = {
	.name		= "aic_hsm_device",
	.hart_suspend	= artinchip_hart_suspend,
	.hart_resume = artinchip_hart_resume,
	.hart_start = artinchip_hart_start,
	.hart_stop = artinchip_hart_stop,
};

bool artinchip_cold_boot_allowed(u32 hartid, const struct fdt_match *match)
{
	if (hartid)
		return false;

	return true;
}

int artinchip_early_init(bool cold_boot, const struct fdt_match *match)
{
	if (cold_boot)
		return 0;

	csr_write(0x7C1, 0x10011BF);	//MHCR
	csr_write(0x7C5, 0x3A1AA10C);	//MHINT
	csr_write(0x7C0, 0x438100);	//MXSTATUS
	csr_write(0x7F3, 1);		//MSMPR
	csr_write(0x7C3, 0xA0420002);	//MCCR2

	return 0;
}

int artinchip_final_init(bool cold_boot, const struct fdt_match *match)
{
	if (cold_boot)
		sbi_hsm_set_device(&artinchip_hsm_device);

	return 0;
}

void artinchip_fw_init(void *fdt, const struct fdt_match *match)
{
	const char *compatible = NULL;
	int root_offset = 0;

	root_offset = fdt_path_offset(fdt, "/");
	compatible = fdt_getprop(fdt, root_offset, "compatible", NULL);



	if (!sbi_strncmp(compatible, "artinchip,d33x", 14)) {
		wakeup_address_reg = 0x08020D00;
		cpu_status_reg = 0x08020D08;
		needs_l2_flush = 1;
	}
}

static const struct fdt_match sifive_fu540_match[] = {
	{ .compatible = "artinchip,d33x" },
	{ .compatible = "sifive,fu540" },
	{ .compatible = "sifive,fu540g" },
	{ .compatible = "sifive,fu540-c000" },
	{ .compatible = "sifive,hifive-unleashed-a00" },
	{ },
};

const struct platform_override sifive_fu540 = {
	.match_table = sifive_fu540_match,
	.tlbr_flush_limit = sifive_fu540_tlbr_flush_limit,
	.early_init = artinchip_early_init,
	.final_init = artinchip_final_init,
	.fw_init = artinchip_fw_init,
	.cold_boot_allowed = artinchip_cold_boot_allowed,
};
