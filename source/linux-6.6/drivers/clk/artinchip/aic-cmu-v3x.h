/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * Shared register definitions and table declarations for CMU v3.x driver.
 * Each SoC version provides its own tables file (e.g. aic-cmu-v30-tables.c).
 */

#ifndef __AIC_CMU_V3X_H
#define __AIC_CMU_V3X_H

#include "clk-aic.h"
#include "clk-reset.h"

#define PARENT(_parent) ((const char *[]) { _parent })

/* clk-out */
#define CLK_OUT_REG(x)		((x) * 0x4 + 0x00E0)	/* 0 ~ 3 */
#define CLK_AXI_REG		(0x0100)
#define CLK_AHB_REG		(0x0110)
#define CLK_APB_REG		(0x0120)
#define CLK_CPU0_REG		(0x0180)
#define CLK_CPU1_REG		(0x0190)
#define RST_ENTRY_CPU0_REG	(0x0184)
#define RST_ENTRY_CPU1_REG	(0x0194)
#define CLK_PRE_DIV(x)		((x) * 0x4 + 0x01C0)	/* 0 ~ 7 */

#define CLK_WDOG_REG		(0x020C)
#define CLK_DDR_REG		(0x0210)
#define CLK_DDR_PHY_REG		(0x0214)
#define CLK_DISP0_SCLK_REG	(0x0220)
#define CLK_DISP0_PIX_REG	(0x0224)
#define CLK_DISP1_SCLK_REG	(0x0228)
#define CLK_DISP1_PIX_REG	(0x022C)
#define CLK_AUDIO_SCLK_REG	(0x0230)
#define CLK_DMA0_REG		(0x0400)
#define CLK_DMA1_REG		(0x0404)
#define CLK_CE_REG		(0x0418)
#define CLK_USB_DEV_REG		(0x041C)
#define CLK_USBH0_REG		(0x0420)
#define CLK_USBH1_REG		(0x0424)
#define CLK_USB_PHY0_REG	(0x0430)
#define CLK_USB_PHY1_REG	(0x0434)
#define CLK_EMAC0_REG		(0x0440)
#define CLK_EMAC1_REG		(0x0444)
#define CLK_EMAC2_REG		(0x0448)
#define CLK_MCAN0_REG		(0x0450)
#define CLK_MCAN1_REG		(0x0454)
/* V30 aliases: GMAC = EMAC, CANFD = MCAN */
#define CLK_GMAC0_REG		CLK_EMAC0_REG
#define CLK_GMAC1_REG		CLK_EMAC1_REG
#define CLK_GMAC2_REG		CLK_EMAC2_REG
#define CLK_CANFD0_REG		CLK_MCAN0_REG
#define CLK_CANFD1_REG		CLK_MCAN1_REG
#ifdef CONFIG_CLK_ARTINCHIP_V30
#define CLK_XSPI_REG		(0x045C)
#endif
#define CLK_QSPI_REG(x)		((x) * 0x4+ 0x0460)	/* 0 ~ 3 */
#define CLK_SDMC_REG(x)		((x) * 0x4+ 0x0470)	/* 0 ~ 2 */
#define CLK_PBUS_REG		(0x04A0)
#define CLK_SYSCFG_REG		(0x0800)
#define CLK_SPIENC_REG		(0x0810)
#define CLK_PWMCS_REG		(0x0814)
#define CLK_MTOP_REG		(0x081C)
#define CLK_I2S_REG(x)		((x) * 0x4+ 0x0820)	/* 0 ~ 2 */
#define CLK_SAI_REG		(0x082C)
#define CLK_AUDIO_REG		(0x0830)
#define CLK_GPIO_REG		(0x083C)
#define CLK_UART_REG(x)		((x) * 0x4+ 0x0840)	/* 0 ~ 7 */
#define CLK_LCD0_REG		(0x0880)
#define CLK_LVDS_TX0_REG	(0x0884)
#define CLK_MIPIDSI_TX0_REG	(0x0888)
#define CLK_DVP_REG		(0x0890)
#define CLK_MIPI_CSI_REG	(0x0898)
#define CLK_LCD1_REG		(0x08A0)
#define CLK_LVDS_TX1_REG	(0x08A4)
#define CLK_LVDS_PHY0_REG	(0x08A8)
#define CLK_LVDS_PHY1_REG	(0x08AC)
#define CLK_TVE_REG		(0x08B4)
#define CLK_DE_REG		(0x08C0)
#define CLK_GE_REG		(0x08C4)
#define CLK_VE_REG		(0x08C8)
#define CLK_DIT_REG		(0x08CC)
#define CLK_SID_REG		(0x0904)

/* clk-core system */
#define CLK_I2C_REG(x)		((x) * 0x4 + 0x0960)	/* 0 ~ 3 */
#define CLK_XPWM0_3_REG(x)	((x) * 0x4 + 0x0990)	/* 0 ~ 3 */
#define CLK_ADCIM_REG		(0x09A0)
#define CLK_GPAI_REG		(0x09A4)
#define CLK_RTP_REG		(0x09A8)
#define CLK_THS_REG		(0x09AC)
#define CLK_XPWM4_7_REG(x)	((x) * 0x4 + 0x09C0)	/* 4 ~ 7 */
#define CLK_GPT_REG(x)		((x) * 0x4 + 0x0A00)	/* V30: 0 ~ 5, V31: 0 ~ 3 */

/* Version-specific register defines */
#ifdef CONFIG_CLK_ARTINCHIP_V30
#define CLK_DCE_REG		(0x0414)
#define CLK_MIPI_DPHY0_REG	(0x088C)
#define CLK_DVP_SAMPLE_REG	(0x0894)
#define CLK_MIPI_DPHY1_REG	(0x089C)
#define CLK_CMP_REG		(0x09E4)
#else
#define CLK_AXI1_REG		(0x0104)
/* V3.1 only: splits cpu_src SEL=1 into dpll0 / pll_int0 */
#define CLK_DBG_CPU_REG		(0x018C)
#define CLK_MIPIDSI_TX1_REG	(0x088C)
#define CLK_LVDS_RX_REG		(0x089C)
#define CLK_MIPIDSI_RX_REG	(0x08B0)
#define CLK_MIPI_DPHY0_REG	(0x08B8)
#define CLK_MIPI_DPHY1_REG	(0x08BC)
#endif

/* clk-dpll */
#define CLK_DPLL_CFG0_REG(x)	((x) * 0x10 + 0x0E00)	/* 0 ~ 4 */
#define CLK_DPLL_CFG1_REG(x)	((x) * 0x10 + 0x0E04)	/* 0 ~ 4 */
#define CLK_DPLL_CFG2_REG(x)	((x) * 0x10 + 0x0E08)	/* 0 ~ 4 */
#define CLK_DPLL_STS_REG(x)	((x) * 0x10 + 0x0E0C)	/* 0 ~ 4 */

/* clk-pll_int */
#define CLK_PLL_INT_CFG_REG(x)	((x) * 0x10 + 0x0F00)	/* 0 ~ 1 */
#define CLK_PLL_INT_STS_REG(x)	((x) * 0x10 + 0x0F0C)	/* 0 ~ 1 */

/* clk-pll_fra */
#define CLK_PLL_FRA_GEN_REG(x)	((x) * 0x10 + 0x0F80)	/* 0 ~ 2 */
#define CLK_PLL_FRA_CFG_REG(x)	((x) * 0x10 + 0x0F84)	/* 0 ~ 2 */
#define CLK_PLL_FRA_SDM_REG(x)	((x) * 0x10 + 0x0F88)	/* 0 ~ 2 */
#define CLK_PLL_FRA_STS_REG(x)	((x) * 0x10 + 0x0F8C)	/* 0 ~ 2 */

#define CLK_WR_CFG_REG		(0x0FE8)

#define PLL_COM_REG		(0x0FF0)
#define PLL_IN_REG		(0x0FF4)
#define CMU_AFE_VER_REG		(0x0FF8)
#define CMU_VER_REG		(0x0FFC)
#define CMU_NO_REG		(0)

/* PRCM Real-Time system clk (cross-zone, not present in all SoCs) */
#ifdef CONFIG_CLK_ARTINCHIP_CROSS_ZONE
#define CLK_R_AXI_REG		(0x0100)
#define CLK_R_AHB_REG		(0x0110)
#define CLK_R_CPU_REG		(0x0180)
#define CLK_R_PRE_DIV_REG	(0x01C0)
#define CLK_R_WDOG_REG		(0x020C)
#define CLK_R_DMA_REG		(0x0400)
#define CLK_R_MCAN0_REG		(0x0450)
#define CLK_R_MCAN1_REG		(0x0454)
/* V30 alias: CANFD = MCAN */
#define CLK_R_CANFD0_REG	CLK_R_MCAN0_REG
#define CLK_R_CANFD1_REG	CLK_R_MCAN1_REG
#define CLK_R_SPI_REG		(0x0460)
#define CLK_R_GPIO_REG		(0x083C)
#define CLK_R_UART0_REG		(0x0840)
#define CLK_R_UART1_REG		(0x0844)
#define CLK_R_RTC_REG		(0x0908)
#define CLK_R_GTC_REG		(0x090C)
#define CLK_R_I2C0_REG		(0x0960)
#define CLK_R_I2C1_REG		(0x0964)
#define CLK_R_XPWM0_REG		(0x0990)
#define CLK_R_XPWM1_REG		(0x0994)
#define CLK_R_XPWM2_REG		(0x0998)
#define CLK_R_XPWM3_REG		(0x099C)
#define CLK_R_CIR_REG		(0x09B0)
#define CLK_R_DPLL_CFG0_REG	(0x0E00)
#define CLK_R_DPLL_CFG1_REG	(0x0E04)
#define CLK_R_DPLL_CFG2_REG	(0x0E08)
#define CLK_R_DPLL_STS_REG	(0x0E0C)
#define CLK_R_WR_CFG_REG	(0x0FE8)
#define CLK_R_PLL_INT_CFG_REG	(0x0F00)
#define CLK_R_PLL_INT_STS_REG	(0x0F0C)
#endif

/*
 * Table declarations — each version provides its own definitions
 * in a separate file (e.g. aic-cmu-v30-tables.c, aic-cmu-v34-tables.c).
 */
extern const struct pll_clk_cfg aic_pll_cfg[];
extern const unsigned int aic_pll_cfg_num;

extern const struct dpll_clk_cfg aic_dpll_cfg[];
extern const unsigned int aic_dpll_cfg_num;

extern const struct fixed_parent_clk_cfg aic_fixed_parent_clk_cfg[];
extern const unsigned int aic_fixed_parent_clk_cfg_num;

extern const struct multi_parent_clk_cfg aic_multi_parent_clk_cfg[];
extern const unsigned int aic_multi_parent_clk_cfg_num;

extern const struct auth_clk_cfg aic_auth_clk_cfg[];
extern const unsigned int aic_auth_clk_cfg_num;

extern const struct disp_clk_cfg aic_clk_disp_mod_cfg[];
extern const unsigned int aic_clk_disp_mod_cfg_num;

#ifdef CONFIG_CLK_ARTINCHIP_CROSS_ZONE
extern const struct pll_clk_cfg aic_rtss_pll_cfg[];
extern const unsigned int aic_rtss_pll_cfg_num;

extern const struct fixed_parent_clk_cfg aic_rtss_fixed_parent_clk_cfg[];
extern const unsigned int aic_rtss_fixed_parent_clk_cfg_num;

extern const struct auth_clk_cfg aic_rtss_auth_clk_cfg[];
extern const unsigned int aic_rtss_auth_clk_cfg_num;
#endif

extern const struct aic_reset_variant aic_reset_data;

#endif /* __AIC_CMU_V3X_H */
