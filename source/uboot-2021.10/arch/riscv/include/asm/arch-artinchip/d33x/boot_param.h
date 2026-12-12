/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2020 ArtInChip Technology Co.,Ltd
 * Author: Dehuang Wu <dehuang.wu@artinchip.com>
 */
#ifndef __BOOT_PARAM_H__
#define __BOOT_PARAM_H__

#define set_boot_device(var, device)                                           \
	do {                                                                   \
		(var) &= ~(0xF);                                               \
		(var) |= (device) & (0xF);                                     \
	} while (0)

#define set_boot_reason(var, reason)                                           \
	do {                                                                   \
		(var) &= ~(0xF << 8);                                          \
		(var) |= ((reason) & 0xF) << 8;                                \
	} while (0)

#define get_boot_device(var)     ((var)  &  0xF)
#define get_boot_controller(var) (((var) >> 4) & 0xF)
#define get_boot_reason(var)     (((var) >> 8) & 0xF)
#define get_boot_image_id(var)   (((var) >> 12) & 0xF)

#define BOOT_TIME_SPL_START			(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME)
#define BOOT_TIME_SPL_EXIT			(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 4)
#define BOOT_TIME_UBOOT_START			(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 8)
#define BOOT_TIME_UBOOT_RELOCATE_DONE		(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 12)
#define BOOT_TIME_UBOOT_LOAD_KERNEL_START	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 16)
#define BOOT_TIME_UBOOT_LOAD_KERNEL_DONE	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 20)
#define BOOT_TIME_UBOOT_START_KERNEL		(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 24)

#define BOOT_TIME_SPL_LOAD_IMAGE_START	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 4)
#define BOOT_TIME_SPL_LOAD_IMAGE_DONE	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 8)
#define BOOT_TIME_SPL_KERNEL_LOADED	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 36)
#define BOOT_TIME_SPL_LOGO_START	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 40)
#define BOOT_TIME_SPL_LOGO_READY	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 44)
#define BOOT_TIME_SPL_LOGO_DISPLAY	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 48)
#define BOOT_TIME_SPL_HANDOFF		(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 52)
#define BOOT_TIME_SPL_LOAD_START	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 56)
#define BOOT_TIME_SPL_DECOMPRESS_START	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 60)
#define BOOT_TIME_SPL_DECOMPRESS_DONE	(CONFIG_ARTINCHIP_DEBUG_SPL_BOOT_TIME + 64)

union boot_params {
	/*
	 * Save registers. Later's code use these register value to:
	 * 1. Get parameters from previous boot stage
	 * 2. Return to Boot ROM in some condition
	 *
	 * For SPL:
	 *      a0 is boot param
	 *      a1 is private data address
	 * For U-Boot:
	 *      a0 is hartid from opensbi
	 *      a1 is opensbi param
	 *      a2 is opensbi param
	 *      a3 is boot param from SPL
	 */
	unsigned long regs[22];
	struct {
		unsigned long a[8];  /* a0 ~ a7 */
		unsigned long s[12]; /* s0 ~ s11 */
		unsigned long sp;
		unsigned long ra;
	} r;
};

enum boot_reason {
	BR_COLD_BOOT = 0,
	BR_WARM_BOOT,
};

enum boot_device {
	BD_NONE,
	BD_SDMC0,
	BD_SDMC1,
	BD_SDMC2,
	BD_SPINOR,
	BD_SPINAND,
	BD_SDFAT32,
	BD_USB,
	BD_UART,
	BD_UDISK,
	BD_INVALID,
};

enum boot_controller {
	BC_NONE,
	BC_SDMC0,
	BC_SDMC1,
	BC_SDMC2,
	BC_SPI0,
	BC_SPI1,
	BC_USB,
	BC_UART,
};

#define BD_BOOTROM BD_USB

enum boot_reason aic_get_boot_reason(void);
enum boot_device aic_get_boot_device(void);
enum boot_controller aic_get_boot_controller(void);
int aic_get_boot_image_id(void);
unsigned long aic_timer_get_us(void);

#endif /* __BOOT_PARAM_H__ */
