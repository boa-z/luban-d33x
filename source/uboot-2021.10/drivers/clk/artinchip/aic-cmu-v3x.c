// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  weihui.xu <weihui.xu@artinchip.com>
 */
#include <common.h>
#include <mapmem.h>
#include <clk-uclass.h>
#include <dm.h>
#include <dt-structs.h>
#include <errno.h>
#include <asm/io.h>
#include <dm/device_compat.h>
#include <dm/device-internal.h>
#include <dm/lists.h>
#include <dm/uclass-internal.h>
#include "clk-aic-v2.h"
#include <dt-bindings/clock/artinchip,aic-cmu-v30.h>

/* clk-out */
#define CLK_OUT_REG(x)		((x) * 0x4 + 0x00E0)	/* 0 ~ 3 */
#define CLK_AXI_REG		(0x0100)
#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_AXI1_REG		(0x0104)
#endif
#define CLK_AHB_REG		(0x0110)
#define CLK_APB_REG		(0x0120)
#define CLK_CPU0_REG		(0x0180)
/* CLK_CPU0 CPU_CLK_SEL: 0 = clk_24m, the value the register resets to */
#define CLK_CPU0_SEL_SHIFT	(12)
#define CLK_CPU0_SEL_MASK	(0x3)
#define CLK_CPU1_REG		(0x0190)
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
/* V31: sub-mux of cpu_src SEL=1: 0 = dpll0, 1 = pll_int0 */
#define CLK_DBG_CPU_REG		(0x018C)
#endif
#define RST_ENTRY_CPU0_REG	(0x0184)
#define RST_ENTRY_CPU1_REG	(0x0194)
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_PRE_DIV(x)		((x) * 0x4 + 0x01C0)	/* 0 ~ 7 */
#endif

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
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_DCE_REG		(0x0414)
#endif
#define CLK_CE_REG		(0x0418)
#define CLK_USB_DEV_REG		(0x041C)
#define CLK_USBH0_REG		(0x0420)
#define CLK_USBH1_REG		(0x0424)
#define CLK_USB_PHY0_REG	(0x0430)
#define CLK_USB_PHY1_REG	(0x0434)
#define CLK_GMAC0_REG		(0x0440)
#define CLK_GMAC1_REG		(0x0444)
#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_EMAC2_REG		(0x0448)
#define CLK_MCAN1_REG		(0x0454)
#endif
#define CLK_CANFD_REG		(0x0450)
#define CLK_XSPI_REG		(0x045C)
#define CLK_QSPI_REG(x)		((x) * 0x4 + 0x0460)	/* 0 ~ 3 */
#define CLK_SDMC_REG(x)		((x) * 0x4 + 0x0470)	/* 0 ~ 2 */
#define CLK_PBUS_REG		(0x04A0)
#define CLK_SYSCFG_REG		(0x0800)
#define CLK_SPIENC_REG		(0x0810)
#define CLK_PWMCS_REG		(0x0814)
#define CLK_MTOP_REG		(0x081C)
#define CLK_I2S_REG(x)		((x) * 0x4 + 0x0820)	/* 0 ~ 2 */
#define CLK_SAI_REG		(0x082C)
#define CLK_AUDIO_REG		(0x0830)
#define CLK_GPIO_REG		(0x083C)
#define CLK_UART_REG(x)		((x) * 0x4 + 0x0840)	/* 0 ~ 7 */
#define CLK_LCD0_REG		(0x0880)
#define CLK_LVDS_TX0_REG	(0x0884)
#define CLK_MIPIDSI_TX0_REG	(0x0888)
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_MIPI_DPHY0_REG	(0x088C)
#else
#define CLK_MIPIDSI_TX1_REG	(0x088C)
#endif
#define CLK_DVP_REG		(0x0890)
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_DVP_SAMPLE_REG	(0x0894)
#endif
#define CLK_MIPI_CSI_REG	(0x0898)
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_MIPI_DPHY1_REG	(0x089C)
#else
#define CLK_LVDS_RX_REG		(0x089C)
#endif
#define CLK_LCD1_REG		(0x08A0)
#define CLK_LVDS_TX1_REG	(0x08A4)
#define CLK_LVDS_PHY0_REG	(0x08A8)
#define CLK_LVDS_PHY1_REG	(0x08AC)
#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_MIPIDSI_RX_REG	(0x08B0)
#define CLK_MIPI_DPHY0_REG	(0x08B8)
#define CLK_MIPI_DPHY1_REG	(0x08BC)
#endif
#define CLK_TVE_REG		(0x08B4)
#define CLK_DE_REG		(0x08C0)
#define CLK_GE_REG		(0x08C4)
#define CLK_VE_REG		(0x08C8)
#define CLK_DIT_REG		(0x08CC)
#define CLK_SID_REG		(0x0904)

/* clk-core system */
#define CLK_I2C_REG(x)		((x) * 0x4 + 0x0960)	/* 0 ~ 2 */
#define CLK_XPWM0_3_REG(x)	((x) * 0x4 + 0x0990)	/* 0 ~ 3 */
#define CLK_ADCIM_REG		(0x09A0)
#define CLK_GPAI_REG		(0x09A4)
#define CLK_RTP_REG		(0x09A8)
#define CLK_THS_REG		(0x09AC)
#define CLK_XPWM4_7_REG(x)	((x) * 0x4 + 0x09C0)	/* 4 ~ 7 */
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
#define CLK_CMP_REG		(0x09E4)
#endif
#define CLK_GPT_REG(x)		((x) * 0x4 + 0x0A00)	/* V30: 0 ~ 5, V31: 0 ~ 3 */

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

/* Real-Time system clk */
#define CLK_R_AXI_REG		(0x0100)
#define CLK_R_AHB_REG		(0x0110)
#define CLK_R_CPU_REG		(0x0180)
#define CLK_R_PRE_DIV_REG	(0x01C0)
#define CLK_R_WDOG_REG		(0x020C)
#define CLK_R_DMA_REG		(0x0400)
#define CLK_R_CANFD0_REG	(0x0450)
#define CLK_R_CANFD1_REG	(0x0454)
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
#define CLK_R_PLL_INT_CFG_REG	(0x0F00)
#define CLK_R_PLL_INT_STS_REG	(0x0F0C)

struct aic_clk_plat {
#if CONFIG_IS_ENABLED(OF_PLATDATA)
	struct dtd_artinchip_aic_cmu_v3_0 dtplat;
#endif
};

static struct aic_fixed_rate clk_fixed_rates[] = {
	/*	 id           rate     */
	CLK_FIXED_RATE(CLK_24M,		24000000),
	CLK_FIXED_RATE(CLK_32K,		32768),
};

static struct aic_pll clk_plls[] = {
	CLK_PLL(CLK_PLL_FRA0, CLK_PLL_FRA_GEN_REG(0), CLK_PLL_FRA_CFG_REG(0),
		CLK_PLL_FRA_SDM_REG(0), AIC_PLL_FRA),
	CLK_PLL(CLK_PLL_FRA1, CLK_PLL_FRA_GEN_REG(1), CLK_PLL_FRA_CFG_REG(1),
		CLK_PLL_FRA_SDM_REG(1), AIC_PLL_FRA),
	CLK_PLL(CLK_PLL_FRA2, CLK_PLL_FRA_GEN_REG(2), CLK_PLL_FRA_CFG_REG(2),
		CLK_PLL_FRA_SDM_REG(2), AIC_PLL_FRA),

	CLK_PLL(CLK_PLL_INT0, CLK_PLL_INT_CFG_REG(0), 0, 0, AIC_PLL_INT),
	CLK_PLL(CLK_PLL_INT1, CLK_PLL_INT_CFG_REG(1), 0, 0, AIC_PLL_INT),

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	/* gen_reg points at CFG0; CFG1 sits at +4 like the other PLLs. */
	CLK_PLL(CLK_DPLL0, CLK_DPLL_CFG0_REG(0), 0, 0, AIC_PLL_DPLL),
#endif
};

s8 no_gates[] = {-1};
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
s8 pre_gates[] = {17};
#endif
s8 mod_gates[] = {16};
s8 ahb_gates[] = {21};
s8 apb_gates[] = {20};
s8 ahb_axi_gates[] = {21, 22};
s8 pre_mod_gates[] = {17, 16};
s8 mod_apb_gates[] = {16, 20};
s8 mod_ahb_gates[] = {16, 21};
s8 apb_axi_gates[] = {20, 22};
s8 pre_mod_ahb_gates[] = {17, 16, 21};
s8 pre_mod_apb_gates[] = {17, 16, 20};
s8 pre_mod_ahb_axi_gates[] = {17, 16, 21, 22};
s8 pre_mod_apb_axi_gates[] = {17, 16, 20, 22};
s8 pre1_pre0_mod_gates[] = {18, 17, 16};
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
/* only CPU_CLK_EN (bit16) */
s8 cpu1_gates[] = {16};
s8 disp_if_gates[] = {16, 20};
/* V30 LVDS_PHY0 has only APB_CLK_EN, no MOD_CLK_EN */
s8 lvds_phy_gates[] = {20};
#else
/*
 * dual core shares one occ clock, CLK_CPU1 has only
 * CPU_RSTN (bit24) - no CLK_EN, no SEL/DIV. Rate follows cpu_src.
 */
s8 cpu1_gates[] = {-1};
s8 disp_if_gates[] = {17, 16, 20};
s8 lvds_phy_gates[] = {16, 20};
#endif
/* disp sclk PRE_EN (bit17) */
s8 sclk_gates[] = {17};

struct table_div no_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
};

struct table_div apb_div[] = {
	{
		.shift = -1,
		{
			.div = 2,
		}
	},
};

struct table_div mod_div[] = {
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
};

struct table_div mod_div1[] = {
	{
		.shift = 0,
		{
			.width = 5,
		}
	},
};

struct table_div mod_div2[] = {
	{
		.shift = 0,
		{
			.width = 6,
		}
	},
};

/* disp sclk DIVN, 6-bit, per parent */
struct table_div disp_sclk_div[] = {
	{
		.shift = 0,
		{
			.width = 6,
		}
	},
	{
		.shift = 0,
		{
			.width = 6,
		}
	},
};

/* pixclk: sel0 -> DIVM 8-bit; sel1 (sclk_div_3p5) -> fixed 1 */
struct table_div pixclk_div[] = {
	{
		.shift = 0,
		{
			.width = 8,
		}
	},
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
};

/* dispX_sclk_div_3p5 = sclk * 2 / 7 */
struct table_div div_3p5[] = {
	{
		.shift = -1,
		{
			.div = 7,
		}
	},
};

#if defined(CONFIG_CLK_ARTINCHIP_V30)
/* fixed parent */
static struct aic_fixed_parent_clk clk_fixed_parent[] = {
	/*              id               parent           reg           */
	FPCLK(CLK_APB, CLK_AHB, CMU_NO_REG, no_gates, apb_div),

	FPCLK(CLK_DMA0, CLK_AHB, CLK_DMA0_REG, ahb_axi_gates, no_div),
	FPCLK(CLK_DMA1, CLK_AHB, CLK_DMA1_REG, ahb_axi_gates, no_div),
	FPCLK(CLK_CE, CLK_PLL_INT1, CLK_CE_REG, pre_mod_ahb_axi_gates, mod_div),
	FPCLK(CLK_SYSCFG, CLK_24M, CLK_SYSCFG_REG, apb_gates, no_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_USB_DEV, CLK_AHB, CLK_USB_DEV_REG, ahb_gates, no_div),
	FPCLK(CLK_USBH0, CLK_AHB, CLK_USBH0_REG, ahb_gates, no_div),
	FPCLK(CLK_USBH1, CLK_AHB, CLK_USBH1_REG, ahb_gates, no_div),
	FPCLK(CLK_USB_PHY0, CLK_24M, CLK_USB_PHY0_REG, mod_gates, no_div),
	FPCLK(CLK_USB_PHY1, CLK_24M, CLK_USB_PHY1_REG, mod_gates, no_div),
#endif
	FPCLK(CLK_QSPI0, CLK_PLL_FRA0, CLK_QSPI_REG(0), pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_QSPI1, CLK_PLL_FRA0, CLK_QSPI_REG(1), pre_mod_ahb_gates, mod_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_QSPI2, CLK_PLL_FRA0, CLK_QSPI_REG(2), pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_QSPI3, CLK_PLL_FRA0, CLK_QSPI_REG(3), pre_mod_ahb_gates, mod_div),
#endif
	FPCLK(CLK_SDMC0, CLK_PLL_FRA0, CLK_SDMC_REG(0), pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_SDMC1, CLK_PLL_FRA0, CLK_SDMC_REG(1), pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_SDMC2, CLK_PLL_FRA0, CLK_SDMC_REG(2), pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_SPIENC, CLK_AHB, CLK_SPIENC_REG, ahb_gates, no_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_I2S0, CLK_AUD_SCLK, CLK_I2S_REG(0), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_I2S1, CLK_AUD_SCLK, CLK_I2S_REG(1), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_I2S2, CLK_AUD_SCLK, CLK_I2S_REG(2), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_AUDIO, CLK_AUD_SCLK, CLK_AUDIO_REG, pre_mod_apb_gates, mod_div2),
#endif
	FPCLK(CLK_LCD0, CLK_PLL_FRA2, CLK_LCD0_REG, pre_mod_apb_gates, mod_div),
	FPCLK(CLK_LVDS_TX0, CLK_PLL_FRA2, CLK_LVDS_TX0_REG, mod_apb_gates, mod_div),
	FPCLK(CLK_MIPIDSI_TX0, CLK_PLL_FRA2, CLK_MIPIDSI_TX0_REG, disp_if_gates, mod_div),
	FPCLK(CLK_DE, CLK_PLL_INT1, CLK_DE_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_GE, CLK_PLL_INT1, CLK_GE_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_VE, CLK_PLL_INT1, CLK_VE_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_SID, CLK_24M, CLK_SID_REG, mod_apb_gates, no_div),
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
	FPCLK(CLK_UART0, CLK_PRE_DIV1, CLK_UART_REG(0), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART1, CLK_PRE_DIV1, CLK_UART_REG(1), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART2, CLK_PRE_DIV1, CLK_UART_REG(2), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART3, CLK_PRE_DIV1, CLK_UART_REG(3), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART4, CLK_PRE_DIV1, CLK_UART_REG(4), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART5, CLK_PRE_DIV1, CLK_UART_REG(5), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART6, CLK_PRE_DIV1, CLK_UART_REG(6), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART7, CLK_PRE_DIV1, CLK_UART_REG(7), pre_mod_apb_gates, mod_div),
#else
	FPCLK(CLK_UART0, CLK_PLL_INT1, CLK_UART_REG(0), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART1, CLK_PLL_INT1, CLK_UART_REG(1), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART2, CLK_PLL_INT1, CLK_UART_REG(2), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART3, CLK_PLL_INT1, CLK_UART_REG(3), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART4, CLK_PLL_INT1, CLK_UART_REG(4), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART5, CLK_PLL_INT1, CLK_UART_REG(5), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART6, CLK_PLL_INT1, CLK_UART_REG(6), pre_mod_apb_gates, mod_div),
	FPCLK(CLK_UART7, CLK_PLL_INT1, CLK_UART_REG(7), pre_mod_apb_gates, mod_div),
#endif
	FPCLK(CLK_LVDS_PHY0, CLK_APB, CLK_LVDS_PHY0_REG, lvds_phy_gates, no_div),
	FPCLK(CLK_TVE, CLK_PLL_FRA2, CLK_TVE_REG, disp_if_gates, mod_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_I2C0, CLK_APB, CLK_I2C_REG(0), apb_gates, no_div),
	FPCLK(CLK_I2C1, CLK_APB, CLK_I2C_REG(1), apb_gates, no_div),
	FPCLK(CLK_I2C2, CLK_APB, CLK_I2C_REG(2), apb_gates, no_div),
	FPCLK(CLK_I2C3, CLK_APB, CLK_I2C_REG(3), apb_gates, no_div),
	/* V30: adcim is fed by pre_div2, MOD_CLK_DIV is 5-bit */
	FPCLK(CLK_ADCIM, CLK_PRE_DIV2, CLK_ADCIM_REG, pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_GPAI, CLK_APB, CLK_GPAI_REG, apb_gates, no_div),
	FPCLK(CLK_THS, CLK_APB, CLK_THS_REG, apb_gates, no_div),
	FPCLK(CLK_RTP, CLK_APB, CLK_RTP_REG, apb_gates, no_div),
	FPCLK(CLK_MTOP, CLK_APB, CLK_MTOP_REG, apb_axi_gates, no_div),
	FPCLK(CLK_CMP, CLK_APB, CLK_CMP_REG, apb_gates, no_div),
	FPCLK(CLK_PBUS, CLK_AHB, CLK_PBUS_REG, ahb_gates, no_div),
	FPCLK(CLK_GPIO, CLK_AHB, CLK_GPIO_REG, ahb_gates, no_div),
	FPCLK(CLK_GPT0, CLK_AHB, CLK_GPT_REG(0), ahb_gates, no_div),
	FPCLK(CLK_GPT1, CLK_AHB, CLK_GPT_REG(1), ahb_gates, no_div),
	FPCLK(CLK_GPT2, CLK_AHB, CLK_GPT_REG(2), ahb_gates, no_div),
	FPCLK(CLK_GPT3, CLK_AHB, CLK_GPT_REG(3), ahb_gates, no_div),
	FPCLK(CLK_GPT4, CLK_AHB, CLK_GPT_REG(4), ahb_gates, no_div),
	FPCLK(CLK_GPT5, CLK_AHB, CLK_GPT_REG(5), ahb_gates, no_div),
	FPCLK(CLK_XPWM0, CLK_AHB, CLK_XPWM0_3_REG(0), ahb_gates, no_div),
	FPCLK(CLK_XPWM1, CLK_AHB, CLK_XPWM0_3_REG(1), ahb_gates, no_div),
	FPCLK(CLK_XPWM2, CLK_AHB, CLK_XPWM0_3_REG(2), ahb_gates, no_div),
	FPCLK(CLK_XPWM3, CLK_AHB, CLK_XPWM0_3_REG(3), ahb_gates, no_div),
	FPCLK(CLK_XPWM4, CLK_AHB, CLK_XPWM4_7_REG(0), ahb_gates, no_div),
	FPCLK(CLK_XPWM5, CLK_AHB, CLK_XPWM4_7_REG(1), ahb_gates, no_div),
	FPCLK(CLK_XPWM6, CLK_AHB, CLK_XPWM4_7_REG(2), ahb_gates, no_div),
	FPCLK(CLK_XPWM7, CLK_AHB, CLK_XPWM4_7_REG(3), ahb_gates, no_div),
	FPCLK(CLK_PWMCS, CLK_AHB, CLK_PWMCS_REG, ahb_gates, mod_div),
	FPCLK(CLK_DCE, CLK_AHB, CLK_DCE_REG, ahb_gates, no_div),
	/* V30: emac/mcan are fed by pre_divx */
	FPCLK(CLK_EMAC0, CLK_PRE_DIV2, CLK_GMAC0_REG, pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_EMAC1, CLK_PRE_DIV2, CLK_GMAC1_REG, pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_MCAN0, CLK_PRE_DIV1, CLK_CANFD_REG, pre_mod_ahb_gates, mod_div),
	FPCLK(CLK_DIT, CLK_PLL_INT1, CLK_DIT_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_DVP, CLK_PLL_INT1, CLK_DVP_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_DVP_SAMPLE, CLK_PLL_INT1, CLK_DVP_SAMPLE_REG, pre_mod_gates, mod_div),
	FPCLK(CLK_SAI, CLK_AUD_SCLK, CLK_SAI_REG, pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_MIPI_CSI, CLK_PLL_FRA2, CLK_MIPI_CSI_REG, apb_axi_gates, no_div),
	FPCLK(CLK_MIPI_DPHY0, CLK_PLL_FRA2, CLK_MIPI_DPHY0_REG, mod_apb_gates, no_div),
	FPCLK(CLK_MIPI_DPHY1, CLK_PLL_FRA2, CLK_MIPI_DPHY1_REG, mod_apb_gates, no_div),
	FPCLK(CLK_LCD1, CLK_PLL_FRA2, CLK_LCD1_REG, pre_mod_apb_gates, mod_div),
	FPCLK(CLK_LVDS_TX1, CLK_PLL_FRA2, CLK_LVDS_TX1_REG, disp_if_gates, mod_div),
	/* V30: disp0_sclk is fixed to pll_fra2 */
	FPCLK(CLK_SCLK0, CLK_PLL_FRA2, CLK_DISP0_SCLK_REG, sclk_gates, mod_div2),
	FPCLK_FIXED_FACTOR(CLK_DISP0_SCLK_DIV_3P5, CLK_SCLK0, CMU_NO_REG, no_gates, div_3p5, 2),
	FPCLK_FIXED_FACTOR(CLK_DISP1_SCLK_DIV_3P5, CLK_SCLK1, CMU_NO_REG, no_gates, div_3p5, 2),
#endif
	FPCLK(CLK_DDR, CLK_PLL_FRA0, CLK_DDR_REG, no_gates, mod_div),
};
#elif defined(CONFIG_CLK_ARTINCHIP_V31)
/* R_AHB = R_PLL_INT / 2 (R_CPU) / 3 (R_AHB) = 200MHz */
struct table_div rtss_ahb_div[] = {
	{
		.shift = -1,
		{
			.div = 6,
		}
	},
};

/* fixed parent */
static struct aic_fixed_parent_clk clk_fixed_parent[] = {
	/*              id               parent           reg           */
	FPCLK(CLK_APB, CLK_AHB, CMU_NO_REG, no_gates, apb_div),

	FPCLK(CLK_DMA0, CLK_AHB, CLK_DMA0_REG, ahb_axi_gates, no_div),
	FPCLK(CLK_DMA1, CLK_AHB, CLK_DMA1_REG, ahb_axi_gates, no_div),
	FPCLK(CLK_CE, CLK_PLL_INT1, CLK_CE_REG, pre_mod_ahb_axi_gates, mod_div),
	FPCLK(CLK_SYSCFG, CLK_24M, CLK_SYSCFG_REG, apb_gates, no_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_USB_DEV, CLK_AHB, CLK_USB_DEV_REG, ahb_gates, no_div),
	FPCLK(CLK_USBH0, CLK_AHB, CLK_USBH0_REG, ahb_gates, no_div),
	FPCLK(CLK_USBH1, CLK_AHB, CLK_USBH1_REG, ahb_gates, no_div),
	FPCLK(CLK_USB_PHY0, CLK_24M, CLK_USB_PHY0_REG, mod_gates, no_div),
	FPCLK(CLK_USB_PHY1, CLK_24M, CLK_USB_PHY1_REG, mod_gates, no_div),
#endif
	FPCLK(CLK_QSPI0, CLK_PLL_FRA0, CLK_QSPI_REG(0), pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_QSPI1, CLK_PLL_FRA0, CLK_QSPI_REG(1), pre_mod_ahb_gates, mod_div1),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_QSPI2, CLK_PLL_FRA0, CLK_QSPI_REG(2), pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_QSPI3, CLK_PLL_FRA0, CLK_QSPI_REG(3), pre_mod_ahb_gates, mod_div1),
#endif
	FPCLK(CLK_SDMC0, CLK_PLL_FRA0, CLK_SDMC_REG(0), pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_SDMC1, CLK_PLL_FRA0, CLK_SDMC_REG(1), pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_SDMC2, CLK_PLL_FRA0, CLK_SDMC_REG(2), pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_SPIENC, CLK_AHB, CLK_SPIENC_REG, ahb_gates, no_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_I2S0, CLK_AUD_SCLK, CLK_I2S_REG(0), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_I2S1, CLK_AUD_SCLK, CLK_I2S_REG(1), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_I2S2, CLK_AUD_SCLK, CLK_I2S_REG(2), pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_AUDIO, CLK_AUD_SCLK, CLK_AUDIO_REG, pre_mod_apb_gates, mod_div2),
#endif
	FPCLK(CLK_LCD0, CLK_PLL_FRA2, CLK_LCD0_REG, disp_if_gates, mod_div),
	FPCLK(CLK_LVDS_TX0, CLK_PLL_FRA2, CLK_LVDS_TX0_REG, disp_if_gates, mod_div),
	FPCLK(CLK_MIPIDSI_TX0, CLK_PLL_FRA2, CLK_MIPIDSI_TX0_REG, disp_if_gates, mod_div),
	FPCLK(CLK_LCD1, CLK_PLL_FRA2, CLK_LCD1_REG, pre_mod_apb_gates, mod_div),
	FPCLK(CLK_LVDS_TX1, CLK_PLL_FRA2, CLK_LVDS_TX1_REG, disp_if_gates, mod_div),
	FPCLK(CLK_MIPIDSI_TX1, CLK_PLL_FRA2, CLK_MIPIDSI_TX1_REG, pre_mod_apb_gates, mod_div),
	/* DE is a multi-parent clock, registered in clk_multi_parent */
	FPCLK(CLK_GE, CLK_PLL_INT1, CLK_GE_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_VE, CLK_PLL_INT1, CLK_VE_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_SID, CLK_24M, CLK_SID_REG, mod_apb_gates, no_div),
	FPCLK(CLK_UART0, CLK_PLL_INT1, CLK_UART_REG(0), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART1, CLK_PLL_INT1, CLK_UART_REG(1), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART2, CLK_PLL_INT1, CLK_UART_REG(2), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART3, CLK_PLL_INT1, CLK_UART_REG(3), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART4, CLK_PLL_INT1, CLK_UART_REG(4), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART5, CLK_PLL_INT1, CLK_UART_REG(5), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART6, CLK_PLL_INT1, CLK_UART_REG(6), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_UART7, CLK_PLL_INT1, CLK_UART_REG(7), pre_mod_apb_gates, mod_div1),
	FPCLK(CLK_LVDS_PHY0, CLK_APB, CLK_LVDS_PHY0_REG, lvds_phy_gates, no_div),
	FPCLK(CLK_LVDS_PHY1, CLK_APB, CLK_LVDS_PHY1_REG, mod_apb_gates, no_div),
	FPCLK(CLK_MIPI_DPHY0, CLK_PLL_FRA2, CLK_MIPI_DPHY0_REG, mod_apb_gates, no_div),
	FPCLK(CLK_MIPI_DPHY1, CLK_PLL_FRA2, CLK_MIPI_DPHY1_REG, mod_apb_gates, no_div),
	FPCLK(CLK_TVE, CLK_PLL_FRA2, CLK_TVE_REG, disp_if_gates, mod_div),
	FPCLK(CLK_XPWM0, CLK_AHB, CLK_XPWM0_3_REG(0), ahb_gates, no_div),
	FPCLK(CLK_XPWM1, CLK_AHB, CLK_XPWM0_3_REG(1), ahb_gates, no_div),
	FPCLK(CLK_XPWM2, CLK_AHB, CLK_XPWM0_3_REG(2), ahb_gates, no_div),
	FPCLK(CLK_XPWM3, CLK_AHB, CLK_XPWM0_3_REG(3), ahb_gates, no_div),
	FPCLK(CLK_XPWM4, CLK_AHB, CLK_XPWM4_7_REG(0), ahb_gates, no_div),
	FPCLK(CLK_XPWM5, CLK_AHB, CLK_XPWM4_7_REG(1), ahb_gates, no_div),
	FPCLK(CLK_XPWM6, CLK_AHB, CLK_XPWM4_7_REG(2), ahb_gates, no_div),
	FPCLK(CLK_XPWM7, CLK_AHB, CLK_XPWM4_7_REG(3), ahb_gates, no_div),
#if !defined(CONFIG_SPL_BUILD)
	FPCLK(CLK_I2C0, CLK_APB, CLK_I2C_REG(0), apb_gates, no_div),
	FPCLK(CLK_I2C1, CLK_APB, CLK_I2C_REG(1), apb_gates, no_div),
	FPCLK(CLK_I2C2, CLK_APB, CLK_I2C_REG(2), apb_gates, no_div),
	FPCLK(CLK_I2C3, CLK_APB, CLK_I2C_REG(3), apb_gates, no_div),
	/* V31: adcim is fed by pll_int1, MOD_CLK_DIV is 6-bit */
	FPCLK(CLK_ADCIM, CLK_PLL_INT1, CLK_ADCIM_REG, pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_GPAI, CLK_APB, CLK_GPAI_REG, apb_gates, no_div),
	FPCLK(CLK_THS, CLK_APB, CLK_THS_REG, apb_gates, no_div),
	FPCLK(CLK_RTP, CLK_APB, CLK_RTP_REG, apb_gates, no_div),
	FPCLK(CLK_MTOP, CLK_APB, CLK_MTOP_REG, apb_axi_gates, no_div),
	FPCLK(CLK_PBUS, CLK_AHB, CLK_PBUS_REG, ahb_gates, no_div),
	FPCLK(CLK_GPIO, CLK_AHB, CLK_GPIO_REG, ahb_gates, no_div),
	FPCLK(CLK_GPT0, CLK_AHB, CLK_GPT_REG(0), ahb_gates, no_div),
	FPCLK(CLK_GPT1, CLK_AHB, CLK_GPT_REG(1), ahb_gates, no_div),
	FPCLK(CLK_GPT2, CLK_AHB, CLK_GPT_REG(2), ahb_gates, no_div),
	FPCLK(CLK_GPT3, CLK_AHB, CLK_GPT_REG(3), ahb_gates, no_div),
	FPCLK(CLK_PWMCS, CLK_AHB, CLK_PWMCS_REG, ahb_gates, mod_div),
	/* V31: pre_divx removed, emac/mcan are fed directly by pll_int1 */
	FPCLK(CLK_EMAC0, CLK_PLL_INT1, CLK_GMAC0_REG, pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_EMAC1, CLK_PLL_INT1, CLK_GMAC1_REG, pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_EMAC2, CLK_PLL_INT1, CLK_EMAC2_REG, pre_mod_ahb_gates, mod_div1),
	FPCLK(CLK_MCAN0, CLK_PLL_INT1, CLK_CANFD_REG, pre_mod_ahb_gates, mod_div2),
	FPCLK(CLK_MCAN1, CLK_PLL_INT1, CLK_MCAN1_REG, pre_mod_ahb_gates, mod_div2),
	FPCLK(CLK_DIT, CLK_PLL_INT1, CLK_DIT_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_DVP, CLK_PLL_INT1, CLK_DVP_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_LVDS_RX, CLK_PLL_INT1, CLK_LVDS_RX_REG, pre_mod_apb_axi_gates, mod_div),
	FPCLK(CLK_SAI, CLK_AUD_SCLK, CLK_SAI_REG, pre_mod_apb_gates, mod_div2),
	FPCLK(CLK_MIPI_CSI, CLK_PLL_FRA2, CLK_MIPI_CSI_REG, apb_axi_gates, no_div),
	FPCLK(CLK_MIPIDSI_RX, CLK_AXI, CLK_MIPIDSI_RX_REG, apb_axi_gates, no_div),
	FPCLK_FIXED_FACTOR(CLK_DISP0_SCLK_DIV_3P5, CLK_SCLK0, CMU_NO_REG, no_gates, div_3p5, 2),
	FPCLK_FIXED_FACTOR(CLK_DISP1_SCLK_DIV_3P5, CLK_SCLK1, CMU_NO_REG, no_gates, div_3p5, 2),
#endif
	FPCLK(CLK_DDR, CLK_PLL_FRA0, CLK_DDR_REG, no_gates, mod_div1),
	/* RTSS */
	FPCLK_RTSS(CLK_R_AHB, CLK_R_PLL_INT, CLK_R_AHB_REG,
		   no_gates, rtss_ahb_div),
	FPCLK_RTSS(CLK_R_XPWM0, CLK_R_AHB, CLK_R_XPWM0_REG,
		   ahb_gates, no_div),
	FPCLK_RTSS(CLK_R_XPWM2, CLK_R_AHB, CLK_R_XPWM2_REG,
		   ahb_gates, no_div),
	FPCLK_RTSS(CLK_R_UART0, CLK_R_PLL_INT, CLK_R_UART0_REG,
		   pre_mod_apb_gates, mod_div1),
	FPCLK_RTSS(CLK_R_UART1, CLK_R_PLL_INT, CLK_R_UART1_REG,
		   pre_mod_apb_gates, mod_div1),
};
#endif

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
/* V31 splits SEL=1 into dpll0 (DBG_CPU=0) and pll_int0 (DBG_CPU=1). */
u32 cpu_src_sels[] = {CLK_24M, CLK_DPLL0, CLK_PLL_INT0, CLK_PLL_INT1};
static const struct aic_mux_sel cpu_src_mux2[] = {
	{ .sel = 0, .sub = -1 },	/* clk_24m  */
	{ .sel = 1, .sub =  0 },	/* dpll0    */
	{ .sel = 1, .sub =  1 },	/* pll_int0 */
	{ .sel = 2, .sub = -1 },	/* pll_int1 */
};
#else
u32 cpu_src_sels[] = {CLK_24M, CLK_PLL_INT0, CLK_PLL_INT1};
#endif
struct table_div cpu_src_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	{
		.shift = 4,
		{
			.width = 3,
		}
	},
#else
	{
		.shift = -1,
		{
			.div = 2,
		}
	},
#endif
};

u32 cpu_src[] = {CLK_CPU_SRC};
struct table_div cpu_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
};

u32 bus_src_sels[] = {CLK_24M, CLK_PLL_INT1};
struct table_div bus_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
};

u32 outclk_src_sels[] = {CLK_PLL_INT1, CLK_PLL_FRA1, CLK_PLL_FRA2};
struct table_div outclk_div[] = {
	{
		.shift = 0,
		{
			.width = 8,
		}
	},
	{
		.shift = 0,
		{
			.width = 8,
		}
	},
	{
		.shift = 0,
		{
			.width = 8,
		}
	},
};

u32 audio_src_sels[] = {CLK_PLL_FRA1, CLK_PLL_INT1};
struct table_div mp_no_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
};

u32 wdog_src_sels[] = {CLK_24M, CLK_32K};
struct table_div wdog_div[] = {
	{
		.shift = -1,
		{
			.div = 750,
		}
	},
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
};

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
u32 prediv12_src_sels[] = {CLK_24M, CLK_PLL_INT1};
u32 prediv4_src_sels[] = {CLK_24M, CLK_PLL_FRA0};
struct table_div prediv124_div[] = {
	{
		.shift = -1,
		{
			.div = 1,
		}
	},
	{
		.shift = 0,
		{
			.div = 3,
		}
	},
};
#endif

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
u32 xspi_src_sels[] = {CLK_PLL_FRA0};
struct table_div xspi_div[] = {
	{
		.shift = 0,
		{
			.div = 3,
		}
	},
};
#endif

#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
u32 axi1_src_sels[] = {CLK_PLL_INT1, CLK_PLL_INT0};
struct table_div axi1_div[] = {
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
};
#endif

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
u32 de_src_sels[] = {CLK_PLL_INT1, CLK_PLL_INT0};
struct table_div de_div[] = {
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
	{
		.shift = 0,
		{
			.width = 3,
		}
	},
};
u32 sclk0_src_sels[] = {CLK_PLL_FRA2, CLK_DPLL0};
#endif

u32 disp1_src_sels[] = {CLK_PLL_FRA2, CLK_PLL_FRA1};
u32 pix0_src_sels[] = {CLK_SCLK0, CLK_DISP0_SCLK_DIV_3P5};
u32 pix1_src_sels[] = {CLK_SCLK1, CLK_DISP1_SCLK_DIV_3P5};

static struct aic_multi_parent_clk clk_multi_parent[] = {
	MPCLK(CLK_AXI,  bus_src_sels, CLK_AXI_REG, no_gates, 12, 1, bus_div),
#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
	MPCLK(CLK_AXI1, axi1_src_sels, CLK_AXI1_REG, pre_mod_gates, 12, 1, axi1_div),
#endif
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	MPCLK(CLK_DE, de_src_sels, CLK_DE_REG, pre_mod_apb_axi_gates, 12, 1, de_div),
#endif
	MPCLK(CLK_AHB,  bus_src_sels, CLK_AHB_REG, no_gates, 12, 1, bus_div),
	MPCLK(CLK_AUD_SCLK, audio_src_sels, CLK_AUDIO_SCLK_REG, no_gates, 12, 1, mp_no_div),
	MPCLK(CLK_OUT0, outclk_src_sels, CLK_OUT_REG(0), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT1, outclk_src_sels, CLK_OUT_REG(1), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT2, outclk_src_sels, CLK_OUT_REG(2), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT3, outclk_src_sels, CLK_OUT_REG(3), pre_mod_gates, 12, 2, outclk_div),
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
	MPCLK(CLK_PRE_DIV1, prediv12_src_sels, CLK_PRE_DIV(1),
		  pre_gates, 12, 1, prediv124_div),
	MPCLK(CLK_PRE_DIV2, prediv12_src_sels, CLK_PRE_DIV(2),
		  pre_gates, 12, 1, prediv124_div),
	MPCLK(CLK_PRE_DIV4, prediv4_src_sels, CLK_PRE_DIV(4),
		  pre_gates, 12, 1, prediv124_div),
#endif
#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
	/* V31: disp0_sclk can also select dpll0; V30 SCLK0 is in fixed_parent */
	MPCLK(CLK_SCLK0, sclk0_src_sels, CLK_DISP0_SCLK_REG, sclk_gates, 12, 1, disp_sclk_div),
#endif
	MPCLK(CLK_SCLK1, disp1_src_sels, CLK_DISP1_SCLK_REG, sclk_gates, 12, 1, disp_sclk_div),
	MPCLK(CLK_PIX0, pix0_src_sels, CLK_DISP0_PIX_REG, no_gates, 12, 1, pixclk_div),
	MPCLK(CLK_PIX1, pix1_src_sels, CLK_DISP1_PIX_REG, no_gates, 12, 1, pixclk_div),
};

static struct aic_auth_clk clk_auth[] = {
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	AUTHCLK_MUX2(CLK_CPU_SRC, cpu_src_sels, CLK_CPU0_REG, CLK_WR_CFG_REG, 0xA1C,
		     20, 12, 16, no_gates, 12, 2, cpu_src_div,
		     CLK_DBG_CPU_REG, 12, cpu_src_mux2),
#else
	AUTHCLK(CLK_CPU_SRC, cpu_src_sels, CLK_CPU0_REG, CLK_WR_CFG_REG, 0xA1C, 20, 12, 16,
		no_gates, 12, 2, cpu_src_div),
#endif
	AUTHCLK(CLK_CPU0, cpu_src, CLK_CPU0_REG, CLK_WR_CFG_REG, 0xA1C, 20, 12, 16,
		pre1_pre0_mod_gates, 0, 0, cpu_div),
	AUTHCLK(CLK_CPU1, cpu_src, CLK_CPU1_REG, CLK_WR_CFG_REG, 0xA1C, 20, 12, 16,
		cpu1_gates, 0, 0, cpu_div),
	AUTHCLK(CLK_WDOG, wdog_src_sels, CLK_WDOG_REG, CLK_WR_CFG_REG, 0xA1C, 20, 12, 16,
		mod_apb_gates, 12, 1, wdog_div),
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30)
	AUTHCLK(CLK_XSPI, xspi_src_sels, CLK_XSPI_REG, CLK_WR_CFG_REG, 0xA1C, 20, 12,
		16, pre_mod_ahb_axi_gates, 0, 0, xspi_div),
#endif
};

struct aic_clk_tree aic_clktree = {
	.fixed_rate_cnt = ARRAY_SIZE(clk_fixed_rates),
	.pll_cnt = ARRAY_SIZE(clk_plls),
	.fixed_parent_cnt = ARRAY_SIZE(clk_fixed_parent),
	.multi_parent_cnt = ARRAY_SIZE(clk_multi_parent),
	.auth_cnt = ARRAY_SIZE(clk_auth),

	.fixed_rate = clk_fixed_rates,
	.plls = clk_plls,
	.fixed_parent_clk = clk_fixed_parent,
	.multi_parent_clk = clk_multi_parent,
	.auth_clk = clk_auth,
};

#if CONFIG_IS_ENABLED(OF_PLATDATA)
static void aic_pll_init_platdata(struct udevice *dev)
{
	struct aic_clk_plat *plat = dev_get_plat(dev);
	struct dtd_artinchip_aic_cmu_v3_0 *dtplat = &plat->dtplat;
	struct aic_clk_priv *priv = dev_get_priv(dev);
	struct clk clk = {};

	priv->base = map_sysmem(dtplat->reg[0], dtplat->reg[1]);
	clk.dev = dev;

	clk.id = CLK_PLL_FRA0;
	clk_set_rate(&clk, dtplat->pll_frac0);

	clk.id = CLK_PLL_FRA1;
	clk_set_rate(&clk, dtplat->pll_frac1);

	clk.id = CLK_PLL_FRA2;
	clk_set_rate(&clk, dtplat->pll_frac2);

	clk.id = CLK_PLL_INT0;
	clk_set_rate(&clk, dtplat->pll_int0);

	clk.id = CLK_PLL_INT1;
	clk_set_rate(&clk, dtplat->pll_int1);
}
#else
static const char *aic_pll_type_name(enum aic_pll_type type)
{
	switch (type) {
	case AIC_PLL_INT:
		return "int";
	case AIC_PLL_FRA:
		return "fra";
	case AIC_PLL_SDM:
		return "sdm";
	case AIC_PLL_DPLL:
		return "dpll";
	default:
		return "unknown";
	}
}

/*
 * aic,pll-modes = <id mode>, ...;  mode: AIC_PLL_MODE_FRA / AIC_PLL_MODE_SDM
 *
 * Must run before the pll rates are set below: the type decides both how a
 * pll is programmed and how its rate is read back, so applying it later would
 * make the "freq != value" checks below unreliable.
 */
static void aic_pll_apply_dt_mode(struct udevice *dev)
{
	enum aic_pll_type type;
	struct aic_pll *pll;
	int i, n, cnt;
	u32 id, mode;

	cnt = dev_read_size(dev, "aic,pll-modes") / sizeof(u32);
	if (cnt <= 0)
		return;
	if (cnt % 2)
		log_err("cmu: aic,pll-modes expects <id mode> pairs\n");

	for (n = 0; n + 1 < cnt; n += 2) {
		if (dev_read_u32_index(dev, "aic,pll-modes", n, &id) ||
		    dev_read_u32_index(dev, "aic,pll-modes", n + 1, &mode))
			return;

		for (i = 0; i < ARRAY_SIZE(clk_plls); i++) {
			if (clk_plls[i].id == id)
				break;
		}
		if (i == ARRAY_SIZE(clk_plls)) {
			log_err("cmu: aic,pll-modes: no pll with id %u\n", id);
			continue;
		}
		pll = &clk_plls[i];

		if (mode == AIC_PLL_MODE_FRA)
			type = AIC_PLL_FRA;
		else if (mode == AIC_PLL_MODE_SDM)
			type = AIC_PLL_SDM;
		else {
			log_err("cmu: pll id %u: invalid mode %u\n", id, mode);
			return;
		}

		/* pll_int rows keep both registers at 0 */
		if ((type == AIC_PLL_FRA &&
		     (!pll->frac_reg || !pll->sdm_reg)) ||
		    (type == AIC_PLL_SDM && !pll->sdm_reg)) {
			log_err("cmu: pll id %u has no %s registers\n", id,
				aic_pll_type_name(type));
			return;
		}

		if (pll->sub_type != type) {
			log_notice("cmu: pll id %u: type %s -> %s\n", id,
				   aic_pll_type_name(pll->sub_type),
				   aic_pll_type_name(type));
			pll->sub_type = type;
		}
	}
}

static void aic_pll_init_ofdata(struct udevice *dev)
{
	struct aic_clk_priv *priv = dev_get_priv(dev);
	int ret;
	u32 value, freq;
	struct clk clk = {};

	priv->base = dev_read_addr_ptr(dev);

	aic_pll_apply_dt_mode(dev);

	/* "pll-frac0" - usually DDR clock, do nothing */

	ret = dev_read_u32(dev, "pll-frac1", &value);
	if (!ret) {
		clk.id = CLK_PLL_FRA1;
		clk.dev = dev;
		freq = clk_get_rate(&clk);
		if (freq != value)
			clk_set_rate(&clk, value);
		clk_enable(&clk);
	}

	ret = dev_read_u32(dev, "pll-frac2", &value);
	if (!ret) {
		clk.id = CLK_PLL_FRA2;
		clk.dev = dev;
		freq = clk_get_rate(&clk);
		if (freq != value)
			clk_set_rate(&clk, value);
		clk_enable(&clk);
	}

	ret = dev_read_u32(dev, "pll-int0", &value);
	if (!ret) {
		clk.id = CLK_PLL_INT0;
		clk.dev = dev;
		freq = clk_get_rate(&clk);
		if (freq != value)
			clk_set_rate(&clk, value);
		clk_enable(&clk);
	}

	ret = dev_read_u32(dev, "pll-int1", &value);
	if (!ret) {
		clk.id = CLK_PLL_INT1;
		clk.dev = dev;
		freq = clk_get_rate(&clk);
		if (freq != value)
			clk_set_rate(&clk, value);
		clk_enable(&clk);
	}
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	/*
	 * SPL and U-Boot proper build separate DM instances, so this runs twice.
	 * clk_enable() skips a DPLL that is already driving, so the second pass
	 * cannot relock a source the CPU is fetching from. Enable even when the
	 * rate matches: a programmed but disabled DPLL reads back as if it were
	 * running, and reparenting the CPU onto it hangs on the next fetch.
	 */
	ret = dev_read_u32(dev, "dpll", &value);
	if (!ret) {
		clk.id = CLK_DPLL0;
		clk.dev = dev;
		freq = clk_get_rate(&clk);
		if (freq != value)
			clk_set_rate(&clk, value);
		clk_enable(&clk);
	}
#endif
}

static void aic_system_clock_init(struct udevice *dev)
{
	int ret;
	u32 value, freq;
	struct clk clk = {}, pclk = {};

	/* Set ahb bus clock */
	ret = dev_read_u32(dev, "ahb", &value);
	if (!ret) {
		pclk.dev = dev;
		clk.id = CLK_AHB;
		clk.dev = dev;
		if (value == 24000000) {
			pclk.id = CLK_24M;
		} else {
			pclk.id = CLK_PLL_INT1;
		}
		clk_set_parent(&clk, &pclk);
		if (value != 24000000) {
			freq = clk_get_rate(&clk);
			if (freq != value)
				clk_set_rate(&clk, value);
		}
	}

	/* Set axi bus clock */
	ret = dev_read_u32(dev, "axi", &value);
	if (!ret) {
		pclk.dev = dev;
		clk.id = CLK_AXI;
		clk.dev = dev;
		if (value == 24000000) {
			pclk.id = CLK_24M;
		} else {
			pclk.id = CLK_PLL_INT1;
		}
		clk_set_parent(&clk, &pclk);
		if (value != 24000000) {
			freq = clk_get_rate(&clk);
			if (freq != value)
				clk_set_rate(&clk, value);
		}
	}

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	/* Enable axi1 bus clock */
	clk.id = CLK_AXI1;
	clk.dev = dev;
	clk_enable(&clk);
#endif
}

/*
 * Place the CPU on PLL_INT0 unless something already did: a board that names a
 * parent in assigned-clock-parents is set by then, and re-applying the default
 * would drag a core SPL left on DPLL0 back through PLL_INT0, which AXI1 owns.
 * A skipped reparent (target PLL not running) leaves the CPU here too.
 */
static void aic_cpu_clk_fallback(struct udevice *dev)
{
	struct aic_clk_priv *priv = dev_get_priv(dev);
	struct clk clk = {}, pclk = {};
	ulong freq;

	if (((readl((uchar *)priv->base + CLK_CPU0_REG) >> CLK_CPU0_SEL_SHIFT) &
	     CLK_CPU0_SEL_MASK) != 0)
		return;

	pclk.dev = dev;
	pclk.id = CLK_PLL_INT0;
	clk.id = CLK_CPU_SRC;
	clk.dev = dev;
	freq = clk_get_rate(&pclk);
	clk_set_parent(&clk, &pclk);
	clk_set_rate(&clk, freq);
	clk_enable(&clk);
}
#endif

static int aic_clk_probe(struct udevice *dev)
{
#if !CONFIG_IS_ENABLED(OF_PLATDATA)
	struct aic_clk_priv *priv = dev_get_priv(dev);
	fdt_addr_t addr = dev_read_addr_index(dev, 1);

	if (addr != FDT_ADDR_T_NONE)
		priv->cz_base = (void *)(uintptr_t)addr;
#endif
	aic_clk_common_init(dev, &aic_clktree);
#if CONFIG_IS_ENABLED(OF_PLATDATA)
	aic_pll_init_platdata(dev);
#else
	aic_pll_init_ofdata(dev);
#endif
#if !CONFIG_IS_ENABLED(OF_PLATDATA)
	aic_system_clock_init(dev);
#endif

	/*
	 * The CMU is its own clock provider, so the uclass POST pass skips its
	 * assigned-clock-parents (clk.dev != dev at that point). Apply them here
	 * instead, after the PLL rates above are in place.
	 */
	clk_set_defaults(dev, CLK_DEFAULTS_POST_FORCE);
#if !CONFIG_IS_ENABLED(OF_PLATDATA)
	aic_cpu_clk_fallback(dev);
#endif

	dev_dbg(dev, "%s done\n", __func__);
	return 0;
}

static const struct udevice_id aic_clk_ids[] = {
	{ .compatible = "artinchip,aic-cmu-v3.0", },
	{ .compatible = "artinchip,aic-cmu-v3.1", },
	{ .compatible = "artinchip,aic-cmu-v3.4", },
	{ }
};

U_BOOT_DRIVER(artinchip_cmu) = {
	.name		= "artinchip_aic_cmu_v3_x",
	.id		= UCLASS_CLK,
	.of_match	= aic_clk_ids,
	.probe		= aic_clk_probe,
	.priv_auto	= sizeof(struct aic_clk_priv),
	.plat_auto	= sizeof(struct aic_clk_plat),
	.ops		= &artinchip_clk_ops,
};

