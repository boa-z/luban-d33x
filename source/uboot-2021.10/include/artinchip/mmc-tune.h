/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * HS200 tuning parameter (compiled separately into SPL and U-Boot proper).
 *
 * Flow inside one image (falcon fast-boot path, SPL only):
 *   SPL stage 1 (HS52): pre-read the parameter sector from eMMC into the
 *   global slot g_aic_sdmc_tune_param; SPL stage 2 then re-negotiates
 *   HS200 and execute_tuning() consumes the slot via the fast path.
 *
 * A same-image link-time symbol is enough; a cross-image fixed RAM
 * address was considered for SPL -> U-Boot proper sharing but rejected:
 * DRAM size is probed at runtime, so a hard-coded address depends on
 * layout assumptions. The U-Boot proper debug branch is intentionally
 * not optimized: its slot stays empty and execute_tuning() falls back
 * to the full scan, which matches the behaviour before this change.
 *
 * Persistent storage: eMMC user-area LBA0 (protective MBR), offset
 * AIC_SDMC_TUNE_PARAM_OFF inside the boot-code area. The MBR sector
 * carries no CRC (the GPT header CRC lives in LBA1 and the entry-array
 * CRC in LBA2+), and parsers (U-Boot/Linux) only check 0x55AA plus one
 * 0xEE entry, never the boot-code area -- on RISC-V there is no BIOS
 * MBR boot, so those 446 bytes are unused and all-zero. A corrupt
 * parameter only triggers one full rescan (self-healing); writes are
 * whole-sector read-modify-write so 0x55AA/entry0 are preserved, and
 * eMMC single-sector writes are atomic in the controller.
 *
 * Note: rebuilding the GPT (e.g. aicupg USB upgrade) zeroes LBA0, so
 * the parameter is cleared then and recalibrated on the next boot
 * (same as a first boot). A GPT entry-array hole (LBA5) was tried
 * first; the entry-array CRC covered more than the partition count
 * implied and writing it corrupted the primary GPT. Abandoned.
 */

#ifndef _ARTINCHIP_MMC_TUNE_H
#define _ARTINCHIP_MMC_TUNE_H

#include <linux/compiler.h>

#define AIC_SDMC_TUNE_PARAM_MAGIC	0x41494354	/* "AICT" */
#define AIC_SDMC_TUNE_PARAM_SECTOR	0		/* eMMC user LBA0 (PMBR) */
#define AIC_SDMC_TUNE_PARAM_OFF		0x100		/* inside unused boot-code area */

struct aic_sdmc_tune_param {
	u32 magic;
	u8 phase;
	u8 delay;
	u8 sum;		/* (u8)(phase + delay + flags) */
	u8 flags;
} __packed;

/*
 * Parameter slot: filled by the SPL stage-1 disk pre-read, consumed by
 * execute_tuning() in stage 2 (same image). Defined in
 * drivers/mmc/artinchip_mmc.c. Zero-initialized (magic == 0) means "no
 * parameter": execute_tuning() then runs the full scan.
 */
extern struct aic_sdmc_tune_param g_aic_sdmc_tune_param;

/* Read from the parameter slot; on success return 0 and store phase/delay */
static inline int aic_sdmc_tune_param_load(u8 *phase, u8 *delay)
{
	struct aic_sdmc_tune_param *p = &g_aic_sdmc_tune_param;

	if (p->magic != AIC_SDMC_TUNE_PARAM_MAGIC)
		return -1;
	if ((u8)(p->phase + p->delay + p->flags) != p->sum)
		return -1;
	if (p->phase >= 4 || p->delay > 31)
		return -1;
	*phase = p->phase;
	*delay = p->delay;
	return 0;
}

/* Write to the parameter slot (full-scan result / disk pre-read value) */
static inline void aic_sdmc_tune_param_save(u8 phase, u8 delay)
{
	struct aic_sdmc_tune_param *p = &g_aic_sdmc_tune_param;

	p->magic = AIC_SDMC_TUNE_PARAM_MAGIC;
	p->phase = phase;
	p->delay = delay;
	p->flags = 0;
	p->sum = (u8)(phase + delay + p->flags);
}

#endif /* _ARTINCHIP_MMC_TUNE_H */
