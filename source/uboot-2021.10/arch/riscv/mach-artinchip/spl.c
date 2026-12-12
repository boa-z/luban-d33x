// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2020 ArtInChip Technology Co.,Ltd
 * Author: Dehuang Wu <dehuang.wu@artinchip.com>
 */

#include <common.h>
#include <cpu_func.h>
#include <dm.h>
#include <log.h>
#include <clk.h>
#include <blk.h>
#include <mmc.h>
#include <memalign.h>
#include <image.h>
#include <spl.h>
#include <hang.h>
#include <init.h>
#include <debug_uart.h>
#include <asm/arch/boot_param.h>
#include <artinchip/mmc-tune.h>

void __weak spl_board_init(void)
{
	pr_warn("Please implement spl_board_init for your board.\n");
}

u32 spl_boot_device(void)
{
	u32 bootdev = BOOT_DEVICE_NONE;
	enum boot_device bd;

	bd = aic_get_boot_device();
	switch (bd) {
	case BD_USB:
		bootdev = BOOT_DEVICE_RAM;
		break;
	case BD_SDMC0:
		bootdev = BOOT_DEVICE_MMC1;
		break;
	case BD_SDMC1:
	case BD_SDFAT32:
		bootdev = BOOT_DEVICE_MMC2;
		break;
	case BD_SPINOR:
		bootdev = BOOT_DEVICE_SPI;
		break;
	case BD_SPINAND:
		bootdev = BOOT_DEVICE_SPI;
		break;
	default:
		bootdev = BOOT_DEVICE_NONE;
		log_err("Boot device: Unknown, %d\n", (int)bd);
		break;
	}

	return bootdev;
}

u32 spl_mmc_boot_mode(const u32 boot_device)
{
	enum boot_device bd;

	bd = aic_get_boot_device();
	if (bd == BD_SDFAT32)
		return MMCSD_MODE_FS;

	return MMCSD_MODE_RAW;
}

/*
 * HS200 tuning parameter persistence (last sector of eMMC user-area
 * GPT partition 1).
 *
 * Timing constraint: execute_tuning() is called while mmc_init()
 * negotiates HS200, at which point the bus already runs at 198MHz and
 * reading storage is unreliable (no valid sample point yet). The
 * parameter therefore has to be in memory before that moment. A single
 * mmc_init() is enough: mmc.c calls the weak mmc_pre_tuning_param_load()
 * (overridden below) during card startup -- after the card is
 * identified and its ext_csd is read, while the bus still runs at the
 * safe legacy speed -- and that hook reads the persisted parameter into
 * the in-image slot. execute_tuning() then consumes the slot via the
 * fast path (a few ms). With no parameter (first boot / after a GPT
 * rebuild) it runs the full scan (~2.5s, once); the driver stores the
 * result in the slot and we persist it back to the parameter sector
 * after mmc_init() returns (see spl_mmc_init_card() below).
 */

#ifdef MMC_SUPPORTS_TUNING	/* Only SPL builds with HS200 support enabled
				 * implement this; other platforms use the
				 * weak defaults (plain mmc_init and a
				 * no-op pre-tune hook) */

/*
 * Disk helpers operate on eMMC user-area LBA0 (protective MBR), at
 * AIC_SDMC_TUNE_PARAM_OFF inside the unused boot-code area. LBA0 has no
 * CRC (the GPT header CRC lives in LBA1, the entry-array CRC in LBA2+)
 * and parsers never read the boot-code area on RISC-V, so a corrupt
 * parameter only costs one full rescan. All writes are whole-sector
 * read-modify-write so 0x55AA and the 0xEE entry are preserved.
 */

/* Read the parameter from LBA0+OFF into the parameter slot; 0 on success */
static int aic_mmc_tune_param_disk_load(struct mmc *mmc)
{
	struct blk_desc *bd = mmc_get_blk_desc(mmc);
	struct aic_sdmc_tune_param *param;
	u8 *buf;
	u8 phase, delay;
	int ret;

	buf = memalign(ARCH_DMA_MINALIGN, 512);
	if (!buf)
		return -ENOMEM;

	if (blk_dread(bd, AIC_SDMC_TUNE_PARAM_SECTOR, 1, buf) != 1) {
		free(buf);
		return -EIO;
	}

	param = (struct aic_sdmc_tune_param *)(buf + AIC_SDMC_TUNE_PARAM_OFF);
	/* Valid parameter: store it in the slot for execute_tuning() */
	if (param->magic == AIC_SDMC_TUNE_PARAM_MAGIC &&
	    (u8)(param->phase + param->delay + param->flags) == param->sum &&
	    param->phase < 4 && param->delay <= 31) {
		aic_sdmc_tune_param_save(param->phase, param->delay);
		ret = 0;
	} else {
		ret = -EINVAL;	/* no/corrupt parameter: full scan rebuilds it */
	}
	free(buf);

	if (!ret && !aic_sdmc_tune_param_load(&phase, &delay))
		pr_info("SDMC0 tune param loaded (LBA0+0x%x): phase %d delay %d\n",
			AIC_SDMC_TUNE_PARAM_OFF, phase, delay);
	return ret;
}

/* Persist the parameter slot to LBA0+OFF; skip if it already matches */
static int aic_mmc_tune_param_disk_save(struct mmc *mmc)
{
	struct blk_desc *bd = mmc_get_blk_desc(mmc);
	struct aic_sdmc_tune_param *param;
	struct aic_sdmc_tune_param *shm;
	int ret = 0;

	shm = &g_aic_sdmc_tune_param;
	if (shm->magic != AIC_SDMC_TUNE_PARAM_MAGIC)
		return 0;	/* no new parameter this boot (fast-path hit) */

	param = memalign(ARCH_DMA_MINALIGN, 512);
	if (!param)
		return -ENOMEM;

	/* Whole-sector read-modify-write: keep 0x55AA and the 0xEE entry */
	if (blk_dread(bd, AIC_SDMC_TUNE_PARAM_SECTOR, 1, param) == 1 &&
	    !memcmp((u8 *)param + AIC_SDMC_TUNE_PARAM_OFF, shm, sizeof(*shm))) {
		free(param);
		return 0;	/* already matches disk */
	}

	memcpy((u8 *)param + AIC_SDMC_TUNE_PARAM_OFF, shm, sizeof(*shm));
	if (blk_dwrite(bd, AIC_SDMC_TUNE_PARAM_SECTOR, 1, param) != 1) {
		pr_warn("SDMC0 tune param write to LBA0+0x%x failed\n",
			AIC_SDMC_TUNE_PARAM_OFF);
		ret = -EIO;
	} else {
		pr_info("SDMC0 tune param saved (LBA0+0x%x): phase %d delay %d\n",
			AIC_SDMC_TUNE_PARAM_OFF, shm->phase, shm->delay);
	}
	free(param);
	return ret;
}

/*
 * Override mmc_pre_tuning_param_load() in drivers/mmc/mmc.c. It is
 * called from mmc_startup_v4() after the card is identified and its
 * ext_csd is read, while the bus still runs at the safe legacy speed.
 * Read the persisted tuning parameter into the in-image slot here, so
 * that execute_tuning() finds it when the HS200 negotiation starts a
 * few steps later -- a single mmc_init() is then enough (no staged
 * bring-up, no second init).
 */
int mmc_pre_tuning_param_load(struct mmc *mmc)
{
	aic_mmc_tune_param_disk_load(mmc);
	return 0;
}

/* Override the weak spl_mmc_init_card() in common/spl/spl_mmc.c:
 * single mmc_init() (the parameter is pre-loaded by the hook above
 * during startup), then persist a freshly calibrated parameter. */
int spl_mmc_init_card(struct mmc *mmc)
{
	int ret;

	if (!CONFIG_IS_ENABLED(MMC_HS200_SUPPORT))
		return mmc_init(mmc);

	ret = mmc_init(mmc);
	if (ret) {
		pr_err("SDMC0 mmc init failed: %d\n", ret);
		return ret;
	}

	/* A full scan run by execute_tuning() during init left its result
	 * in the slot; persist it (warn only on failure: the next boot
	 * simply recalibrates) */
	aic_mmc_tune_param_disk_save(mmc);

	return 0;
}

#endif /* MMC_SUPPORTS_TUNING */
