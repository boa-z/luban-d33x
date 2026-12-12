// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * Clock and reset tables for CMU V3.0 / V3.1.
 */

#include <dt-bindings/clock/artinchip,aic-cmu-v30.h>
#include <dt-bindings/reset/artinchip,aic-reset-v30.h>
#include "aic-cmu-v3x.h"

/*
 * V30: 3-bit (bits 2:0)  — max divider 8
 * V31: 5-bit (bits 4:0)  — max divider 32
 *      6-bit (bits 5:0)  — max divider 64 (MCAN only)
 */
#ifdef CONFIG_CLK_ARTINCHIP_V30
#define V3X_DIV		3
#define V3X_DIV_MCAN	3
#else
#define V3X_DIV		5
#define V3X_DIV_MCAN	6
#endif

/* ---- Multi-parent source selections ---- */

/*
 * V3.1 splits SEL=1 into dpll0 (DBG_CPU=0) and pll_int0 (DBG_CPU=1), so
 * the list has one entry per logical source and cpu_src_mux2[] carries
 * the encoding. V3.0 has no DBG_CPU and SEL=1 is pll_int0 directly.
 */
#ifdef CONFIG_CLK_ARTINCHIP_V31
static const char *const cpu_src_sels[] = {
	"clk_24m", "dpll0", "pll_int0", "pll_int1",
};

static const struct mux2_sel cpu_src_mux2[] = {
	{ .sel = 0, .sub = -1 },	/* clk_24m  */
	{ .sel = 1, .sub =  0 },	/* dpll0    */
	{ .sel = 1, .sub =  1 },	/* pll_int0 */
	{ .sel = 2, .sub = -1 },	/* pll_int1 */
};
#else
static const char *const cpu_src_sels[] = {
	"clk_24m", "pll_int0", "pll_int1",
};
#endif

struct multi_parent_div cpu_src_div[] = {
	{ .shift = -1, { .div = 1 } },
	{ .shift = 0,  { .width = 3 } },
#ifdef CONFIG_CLK_ARTINCHIP_V31
	/* SEL=2 -> PLL_INT1 / (DIV1 + 1), DIV1 at bits 6:4 */
	{ .shift = 4,  { .width = 3 } },
#else
	/* SEL=2 -> PLL_INT1 / 2 fixed */
	{ .shift = -1, { .div = 2 } },
#endif
};

struct multi_parent_div cpu_div[] = {
	{ .shift = -1, { .div = 1 } },
};

struct multi_parent_div r_cpu_div[] = {
	{ .shift = -1, { .div = 1 } },
	{ .shift = 0,  { .width = 3 } },
	{ .shift = -1, { .div = 1 } },
};

static const char *const bus_src_sels[] = {
	"clk_24m", "pll_int1",
};

struct multi_parent_div bus_div[] = {
	{ .shift = -1, { .div = 1 } },
	{ .shift = 0,  { .width = 3 } },
};

#ifndef CONFIG_CLK_ARTINCHIP_V30
static const char *const axi1_src_sels[] = {
	"pll_int1", "pll_int0"
};

struct multi_parent_div axi1_div[] = {
	{ .shift = 0, { .width = 3 } },
	{ .shift = 0, { .width = 3 } },
};
#endif

static const char *const outclk_src_sels[] = {
	"pll_int1", "pll_fra1", "pll_fra2",
};

struct multi_parent_div outclk_div[] = {
	{ .shift = 0, { .width = 8 } },
	{ .shift = 0, { .width = 8 } },
	{ .shift = 0, { .width = 8 } },
};

static const char *const audio_src_sels[] = {
	"pll_fra1", "pll_int1",
};

struct multi_parent_div no_div[] = {
	{ .shift = -1, { .div = 1 } },
	{ .shift = -1, { .div = 1 } },
};

static const char *const disp1_src_sels[] = {
	"pll_fra2", "pll_fra1",
};

struct multi_parent_div disp1_div[] = {
	{ .shift = 0, { .width = 6 } },
	{ .shift = 0, { .width = 6 } },
};

#ifdef CONFIG_CLK_ARTINCHIP_V31
static const char *const disp0_src_sels[] = {
	"pll_fra2", "dpll0",
};

static const char *const de_src_sels[] = {
	"pll_int1", "pll_int0",
};

struct multi_parent_div de_div[] = {
	{ .shift = 0, { .width = 3 } },
	{ .shift = 0, { .width = 3 } },
};
#endif

static const char *const wdog_src_sels[] = {
	"clk_24m", "clk_32k",
};

struct multi_parent_div wdog_div[] = {
	{ .shift = -1, { .div = 750 } },
	{ .shift = -1, { .div = 1 } },
};

static const char *const r_cpu_src_sels[] = {
	"clk_24m", "r_pll_int", "clk_32k",
};

static const char *const sleep_src_sels[] = {
	"r_pll_int", "clk_32k",
};

#ifdef CONFIG_CLK_ARTINCHIP_V30
static const char *const prediv12_src_sels[] = {
	"clk_24m", "pll_int1",
};

static const char *const prediv4_src_sels[] = {
	"clk_24m", "pll_fra0",
};
#endif

static const char *const pixclk0_src_sels[] = {
	"disp0_sclk", "disp0_sclk_div_3p5",
};

static const char *const pixclk1_src_sels[] = {
	"disp1_sclk", "disp1_sclk_div_3p5",
};

struct multi_parent_div pixclk_div[] = {
	{ .shift = 0,  { .width = 8 } },
	{ .shift = -1, { .div = 1 } },
};

#ifdef CONFIG_CLK_ARTINCHIP_V30
struct multi_parent_div prediv124_div[] = {
	{ .shift = -1, { .div = 1 } },
	{ .shift = 0,  { .div = 3 } },
};
#endif

struct multi_parent_div xspi_div[] = {
	{ .shift = 0, { .div = 3 } },
};

/* ---- Gate arrays ---- */

s8 no_gates[] = {-1};
#ifdef CONFIG_CLK_ARTINCHIP_V30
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

#ifdef CONFIG_CLK_ARTINCHIP_V30
s8 disp_if_gates[] = {16, 20};
/* V30 LVDS_PHY0 has only APB_CLK_EN, no MOD_CLK_EN */
s8 lvds_phy_gates[] = {20};
#else
s8 disp_if_gates[] = {17, 16, 20};
s8 lvds_phy_gates[] = {16, 20};
#endif
/*toggled by TVE driver in HD format */
s8 tve_hd_gates[] = {8};

/* ---- PLL clocks ---- */

const struct pll_clk_cfg aic_pll_cfg[] = {
	PLL_INT(CLK_PLL_INT0, "pll_int0", PARENT("clk_24m"),
		CLK_PLL_INT_CFG_REG(0), 0),
	PLL_INT(CLK_PLL_INT1, "pll_int1", PARENT("clk_24m"),
		CLK_PLL_INT_CFG_REG(1), 0),
	PLL_SDM(CLK_PLL_FRA0, "pll_fra0", PARENT("clk_24m"),
		CLK_PLL_FRA_GEN_REG(0), CLK_PLL_FRA_CFG_REG(0),
		CLK_PLL_FRA_SDM_REG(0), CLK_IS_CRITICAL),
	PLL_SDM(CLK_PLL_FRA1, "pll_fra1", PARENT("clk_24m"),
		CLK_PLL_FRA_GEN_REG(1), CLK_PLL_FRA_CFG_REG(1),
		CLK_PLL_FRA_SDM_REG(1), 0),
	/*
	 * Display serial clock parent. Must be fractional PLL (not SDM-only):
	 * otherwise CFG1/SDM stay wrong and pixel timing drifts vs bare-metal.
	 */
	PLL_FRA(CLK_PLL_FRA2, "pll_fra2", PARENT("clk_24m"),
		CLK_PLL_FRA_GEN_REG(2), CLK_PLL_FRA_CFG_REG(2),
		CLK_PLL_FRA_SDM_REG(2), 0),
};
const unsigned int aic_pll_cfg_num = ARRAY_SIZE(aic_pll_cfg);

/* ---- DPLL clocks ---- */

const struct dpll_clk_cfg aic_dpll_cfg[] = {
	DPLL(CLK_DPLL0, "dpll0", PARENT("clk_24m"), CLK_DPLL_CFG0_REG(0), 0),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	DPLL(CLK_DPLL1, "dpll1", PARENT("clk_24m"), CLK_DPLL_CFG0_REG(1), 0),
	DPLL(CLK_DPLL2, "dpll2", PARENT("clk_24m"), CLK_DPLL_CFG0_REG(2), 0),
	DPLL(CLK_DPLL3, "dpll3", PARENT("clk_24m"), CLK_DPLL_CFG0_REG(3), 0),
	DPLL(CLK_DPLL4, "dpll4", PARENT("clk_24m"), CLK_DPLL_CFG0_REG(4), 0),
#endif
};
const unsigned int aic_dpll_cfg_num = ARRAY_SIZE(aic_dpll_cfg);

/* ---- RTSS PLL clock ---- */

const struct pll_clk_cfg aic_rtss_pll_cfg[] = {
	PLL_INT(CLK_R_PLL_INT, "r_pll_int", PARENT("clk_24m"),
		CLK_R_PLL_INT_CFG_REG, CLK_IS_CRITICAL),
};
const unsigned int aic_rtss_pll_cfg_num = ARRAY_SIZE(aic_rtss_pll_cfg);

/* ---- Fixed parent clocks ---- */

const struct fixed_parent_clk_cfg aic_fixed_parent_clk_cfg[] = {
	/* parent --> clk_24M */
	FPCLK(CLK_SYSCFG, "syscfg", PARENT("clk_24m"), CLK_SYSCFG_REG, apb_gates, 0, 0),
	FPCLK(CLK_SID, "sid", PARENT("clk_24m"), CLK_SID_REG, mod_apb_gates, 0, 0),
	FPCLK(CLK_USB_PHY0, "usb_phy0", PARENT("clk_24m"), CLK_USB_PHY0_REG, mod_gates, 0, 0),
	FPCLK(CLK_USB_PHY1, "usb_phy1", PARENT("clk_24m"), CLK_USB_PHY1_REG, mod_gates, 0, 0),

	/* parent --> ahb */
	FPCLK(CLK_DMA0,    "dma0",      PARENT("ahb"),  CLK_DMA0_REG,    ahb_axi_gates, 0, 0),
	FPCLK(CLK_DMA1,    "dma1",      PARENT("ahb"),  CLK_DMA1_REG,    ahb_axi_gates, 0, 0),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	FPCLK(CLK_DCE,     "dce",       PARENT("ahb"),  CLK_DCE_REG,     ahb_gates, 0, 0),
	FPCLK(CLK_CMP,     "cpm",       PARENT("apb"),  CLK_CMP_REG,     apb_gates, 0, 0),
	FPCLK(CLK_DVP_SAMPLE, "dvp_sample", PARENT("pll_int1"),
	      CLK_DVP_SAMPLE_REG, pre_mod_gates, 0, 3),
#endif
	FPCLK(CLK_PBUS,    "pbus",      PARENT("ahb"),  CLK_PBUS_REG,    ahb_gates, 0, 0),
	FPCLK(CLK_USB_DEV, "usb_dev",   PARENT("ahb"),  CLK_USB_DEV_REG, ahb_gates, 0, 0),
	FPCLK(CLK_USBH0,   "usb_host0", PARENT("ahb"),  CLK_USBH0_REG,   ahb_gates, 0, 0),
	FPCLK(CLK_USBH1,   "usb_host1", PARENT("ahb"),  CLK_USBH1_REG,   ahb_gates, 0, 0),
	FPCLK(CLK_SPIENC,  "spienc",    PARENT("ahb"),  CLK_SPIENC_REG,  ahb_gates, 0, 0),
	FPCLK(CLK_GPIO,    "gpio",      PARENT("ahb"),  CLK_GPIO_REG,    ahb_gates, 0, 0),
	FPCLK(CLK_GPT0,    "gpt0",      PARENT("ahb"),  CLK_GPT_REG(0),  ahb_gates, 0, 0),
	FPCLK(CLK_GPT1,    "gpt1",      PARENT("ahb"),  CLK_GPT_REG(1),  ahb_gates, 0, 0),
	FPCLK(CLK_GPT2,    "gpt2",      PARENT("ahb"),  CLK_GPT_REG(2),  ahb_gates, 0, 0),
	FPCLK(CLK_GPT3,    "gpt3",      PARENT("ahb"),  CLK_GPT_REG(3),  ahb_gates, 0, 0),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	FPCLK(CLK_GPT4,    "gpt4",      PARENT("ahb"),  CLK_GPT_REG(4),  ahb_gates, 0, 0),
	FPCLK(CLK_GPT5,    "gpt5",      PARENT("ahb"),  CLK_GPT_REG(5),  ahb_gates, 0, 0),
#endif
	FPCLK(CLK_XPWM0,   "xpwm0",     PARENT("ahb"),  CLK_XPWM0_3_REG(0), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM1,   "xpwm1",     PARENT("ahb"),  CLK_XPWM0_3_REG(1), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM2,   "xpwm2",     PARENT("ahb"),  CLK_XPWM0_3_REG(2), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM3,   "xpwm3",     PARENT("ahb"),  CLK_XPWM0_3_REG(3), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM4,   "xpwm4",     PARENT("ahb"),  CLK_XPWM4_7_REG(0), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM5,   "xpwm5",     PARENT("ahb"),  CLK_XPWM4_7_REG(1), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM6,   "xpwm6",     PARENT("ahb"),  CLK_XPWM4_7_REG(2), ahb_gates, 0, 0),
	FPCLK(CLK_XPWM7,   "xpwm7",     PARENT("ahb"),  CLK_XPWM4_7_REG(3), ahb_gates, 0, 0),
	FPCLK(CLK_PWMCS,   "pwmcs",     PARENT("ahb"),  CLK_PWMCS_REG,   ahb_gates, 0, 3),

	/* parent --> apb */
	FPCLK(CLK_MTOP,  "mtop",  PARENT("apb"), CLK_MTOP_REG,  apb_axi_gates, 0, 0),
	FPCLK(CLK_I2C0,  "i2c0",  PARENT("apb"), CLK_I2C_REG(0), apb_gates, 0, 0),
	FPCLK(CLK_I2C1,  "i2c1",  PARENT("apb"), CLK_I2C_REG(1), apb_gates, 0, 0),
	FPCLK(CLK_I2C2,  "i2c2",  PARENT("apb"), CLK_I2C_REG(2), apb_gates, 0, 0),
	FPCLK(CLK_I2C3,  "i2c3",  PARENT("apb"), CLK_I2C_REG(3), apb_gates, 0, 0),
	FPCLK(CLK_GPAI,  "gpai",  PARENT("apb"), CLK_GPAI_REG,  apb_gates, 0, 0),
	FPCLK(CLK_THS,   "ths",   PARENT("apb"), CLK_THS_REG,   apb_gates, 0, 0),
	FPCLK(CLK_RTP,   "rtp",   PARENT("apb"), CLK_RTP_REG,   apb_gates, 0, 0),
	/* parent --> pll_int1 */
	FPCLK(CLK_CE,   "ce",      PARENT("pll_int1"), CLK_CE_REG, pre_mod_ahb_axi_gates, 0, 3),
#ifdef CONFIG_CLK_ARTINCHIP_V31
	FPCLK(CLK_GE,  "artvg",   PARENT("pll_int1"), CLK_GE_REG, pre_mod_apb_axi_gates, 0, 3),
#else
	FPCLK(CLK_DE,   "de",      PARENT("pll_int1"), CLK_DE_REG, pre_mod_apb_axi_gates, 0, 3),
	FPCLK(CLK_GE,   "ge",      PARENT("pll_int1"), CLK_GE_REG, pre_mod_apb_axi_gates, 0, 3),
#endif
	FPCLK(CLK_VE,   "ve",      PARENT("pll_int1"), CLK_VE_REG, pre_mod_apb_axi_gates, 0, 3),
	FPCLK(CLK_DIT,  "dit",     PARENT("pll_int1"), CLK_DIT_REG, pre_mod_apb_axi_gates, 0, 3),
	FPCLK(CLK_DVP,  "dvp",     PARENT("pll_int1"), CLK_DVP_REG, pre_mod_apb_axi_gates, 0, 3),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	FPCLK(CLK_UART0, "uart0",  PARENT("pre_div1"), CLK_UART_REG(0), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART1, "uart1",  PARENT("pre_div1"), CLK_UART_REG(1), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART2, "uart2",  PARENT("pre_div1"), CLK_UART_REG(2), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART3, "uart3",  PARENT("pre_div1"), CLK_UART_REG(3), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART4, "uart4",  PARENT("pre_div1"), CLK_UART_REG(4), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART5, "uart5",  PARENT("pre_div1"), CLK_UART_REG(5), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART6, "uart6",  PARENT("pre_div1"), CLK_UART_REG(6), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART7, "uart7",  PARENT("pre_div1"), CLK_UART_REG(7), pre_mod_apb_gates, 0, V3X_DIV),
#else
	FPCLK(CLK_UART0, "uart0",  PARENT("pll_int1"), CLK_UART_REG(0), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART1, "uart1",  PARENT("pll_int1"), CLK_UART_REG(1), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART2, "uart2",  PARENT("pll_int1"), CLK_UART_REG(2), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART3, "uart3",  PARENT("pll_int1"), CLK_UART_REG(3), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART4, "uart4",  PARENT("pll_int1"), CLK_UART_REG(4), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART5, "uart5",  PARENT("pll_int1"), CLK_UART_REG(5), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART6, "uart6",  PARENT("pll_int1"), CLK_UART_REG(6), pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_UART7, "uart7",  PARENT("pll_int1"), CLK_UART_REG(7), pre_mod_apb_gates, 0, V3X_DIV),
#endif
#ifdef CONFIG_CLK_ARTINCHIP_V30
	FPCLK(CLK_EMAC0, "mac0",  PARENT("pre_div2"), CLK_EMAC0_REG, pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_EMAC1, "mac1",  PARENT("pre_div2"), CLK_EMAC1_REG, pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_MCAN0, "mcan0",  PARENT("pre_div1"), CLK_MCAN0_REG, pre_mod_ahb_gates, 0, V3X_DIV_MCAN),
#else
	/* V31: pre_divx removed, EMAC/MCAN are fed directly by PLL_INT1 */
	FPCLK(CLK_EMAC0, "mac0",  PARENT("pll_int1"), CLK_EMAC0_REG, pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_EMAC1, "mac1",  PARENT("pll_int1"), CLK_EMAC1_REG, pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_EMAC2, "emac2",  PARENT("pll_int1"), CLK_EMAC2_REG, pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_MCAN0, "mcan0",  PARENT("pll_int1"), CLK_MCAN0_REG, pre_mod_ahb_gates, 0, V3X_DIV_MCAN),
	FPCLK(CLK_MCAN1, "mcan1",  PARENT("pll_int1"), CLK_MCAN1_REG, pre_mod_ahb_gates, 0, V3X_DIV_MCAN),
#endif
#ifdef CONFIG_CLK_ARTINCHIP_V30
	/* V30: MOD_CLK_DIV is 5-bit (4:0) */
	FPCLK(CLK_ADCIM, "adcim",  PARENT("pre_div2"), CLK_ADCIM_REG, pre_mod_apb_gates, 0, 5),
#else
	/* V31: MOD_CLK_DIV is 6-bit (5:0) */
	FPCLK(CLK_ADCIM, "adcim",  PARENT("pll_int1"), CLK_ADCIM_REG, pre_mod_apb_gates, 0, 6),
#endif
	FPCLK(CLK_MIPI_CSI, "mipi-csi", PARENT("pll_fra2"), CLK_MIPI_CSI_REG, apb_axi_gates, 0, 0),

	/* parent --> pll_fra0 */
	FPCLK(CLK_SDMC0, "sdmc0", PARENT("pll_fra0"), CLK_SDMC_REG(0), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_SDMC1, "sdmc1", PARENT("pll_fra0"), CLK_SDMC_REG(1), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_SDMC2, "sdmc2", PARENT("pll_fra0"), CLK_SDMC_REG(2), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_QSPI0, "qspi0", PARENT("pll_fra0"), CLK_QSPI_REG(0), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_QSPI1, "qspi1", PARENT("pll_fra0"), CLK_QSPI_REG(1), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_QSPI2, "qspi2", PARENT("pll_fra0"), CLK_QSPI_REG(2), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_QSPI3, "qspi3", PARENT("pll_fra0"), CLK_QSPI_REG(3), pre_mod_ahb_gates, 0, V3X_DIV),
	FPCLK(CLK_DDR, "ddr", PARENT("pll_fra0"), CLK_DDR_REG, no_gates, 0, V3X_DIV),

	/* parent --> disp sclk */
	FPCLK(CLK_LCD0, "lcd0", PARENT("disp0_sclk"), CLK_LCD0_REG, pre_mod_apb_gates, 0, 3),
	FPCLK(CLK_LVDS_TX0, "lvds-tx0", PARENT("disp0_sclk"), CLK_LVDS_TX0_REG, pre_mod_apb_gates, 0, 3),
	FPCLK(CLK_MIPIDSI_TX0, "mipidsi-tx0", PARENT("disp0_sclk"),
	      CLK_MIPIDSI_TX0_REG, disp_if_gates, 0, 3),
	FPCLK(CLK_MIPI_DPHY0, "mipi-dphy0", PARENT("disp0_sclk"),
	      CLK_MIPI_DPHY0_REG, mod_apb_gates, 0, 0),
	FPCLK(CLK_LCD1,  "lcd1",  PARENT("disp1_sclk"), CLK_LCD1_REG, pre_mod_apb_gates, 0, 3),
	FPCLK(CLK_LVDS_TX1, "lvds-tx1", PARENT("disp1_sclk"), CLK_LVDS_TX1_REG, pre_mod_apb_gates, 0, 3),
	FPCLK(CLK_TVE,   "tve",   PARENT("disp1_sclk"), CLK_TVE_REG,  pre_mod_apb_gates, 0, 3),
	/* Gate-only TVE HD 4x, parent "tve" keeps enable order */
	FPCLK(CLK_TVE_HD, "tve-hd", PARENT("tve"), CLK_TVE_REG, tve_hd_gates, 0, 0),
	FPCLK(CLK_MIPI_DPHY1, "mipi-dphy1", PARENT("pll_fra2"), CLK_MIPI_DPHY1_REG,
	      mod_apb_gates, 0, 0),
	/* parent --> audio_sclk */
	FPCLK(CLK_I2S0,  "i2s0",  PARENT("audio_sclk"), CLK_I2S_REG(0), pre_mod_apb_gates, 0, 6),
	FPCLK(CLK_I2S1,  "i2s1",  PARENT("audio_sclk"), CLK_I2S_REG(1), pre_mod_apb_gates, 0, 6),
	FPCLK(CLK_I2S2,  "i2s2",  PARENT("audio_sclk"), CLK_I2S_REG(2), pre_mod_apb_gates, 0, 6),
	FPCLK(CLK_AUDIO, "audio", PARENT("audio_sclk"), CLK_AUDIO_REG, pre_mod_apb_gates, 0, 6),
	FPCLK(CLK_SAI,   "sai",   PARENT("audio_sclk"), CLK_SAI_REG,   pre_mod_apb_gates, 0, 6),
	FPCLK_FIXED_FACTOR(CLK_APB, "apb", PARENT("ahb"), CMU_NO_REG, no_gates, 1, 2),
	FPCLK_FIXED_FACTOR(CLK_DISP0_SCLK_DIV_3P5, "disp0_sclk_div_3p5", PARENT("disp0_sclk"),
			   CMU_NO_REG, no_gates, 2, 7),
	FPCLK_FIXED_FACTOR(CLK_DISP1_SCLK_DIV_3P5, "disp1_sclk_div_3p5", PARENT("disp1_sclk"),
			   CMU_NO_REG, no_gates, 2, 7),
#ifndef CONFIG_CLK_ARTINCHIP_V30
	FPCLK(CLK_MIPIDSI_TX1, "mipidsi-tx1", PARENT("disp1_sclk"),
	      CLK_MIPIDSI_TX1_REG, pre_mod_apb_gates, 0, 3),
	FPCLK(CLK_LVDS_RX, "lvds-rx", PARENT("pll_int1"), CLK_LVDS_RX_REG,
	      pre_mod_apb_axi_gates, 0, 3),
	FPCLK(CLK_MIPIDSI_RX, "mipidsi-rx", PARENT("axi"), CLK_MIPIDSI_RX_REG,
	      apb_axi_gates, 0, 0),
#endif
	FPCLK(CLK_LVDS_PHY0, "lvds_phy0", PARENT("apb"), CLK_LVDS_PHY0_REG,
	      lvds_phy_gates, 0, 0),
#ifdef CONFIG_CLK_ARTINCHIP_V31
	FPCLK(CLK_LVDS_PHY1, "lvds_phy1", PARENT("apb"), CLK_LVDS_PHY1_REG,
	      mod_apb_gates, 0, 0),
#endif
};
const unsigned int aic_fixed_parent_clk_cfg_num = ARRAY_SIZE(aic_fixed_parent_clk_cfg);

/* ---- RTSS fixed parent clocks ---- */

const struct fixed_parent_clk_cfg aic_rtss_fixed_parent_clk_cfg[] = {
	FPCLK(CLK_R_UART0,  "r_uart0",  PARENT("r_pll_int"), CLK_R_UART0_REG, pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_R_UART1,  "r_uart1",  PARENT("r_pll_int"), CLK_R_UART1_REG, pre_mod_apb_gates, 0, V3X_DIV),
	FPCLK(CLK_R_RTC,  "r_rtc",  PARENT("clk_32k"), CLK_R_RTC_REG,  apb_gates, 0, 0),
	FPCLK(CLK_R_AXI,  "r_axi",  PARENT("r_cpu"), CLK_R_AXI_REG,  no_gates, 0, 2),
	FPCLK(CLK_R_AHB,  "r_ahb",  PARENT("r_cpu"), CLK_R_AHB_REG,  no_gates, 0, 2),
	FPCLK(CLK_R_DMA,  "r_dma",  PARENT("r_ahb"), CLK_R_DMA_REG,  ahb_axi_gates, 0, 0),
#ifdef CONFIG_CLK_ARTINCHIP_V31
	/* V31: R_APB is fixed 24MHz (1:1), no divider in PRCM */
	FPCLK_FIXED_FACTOR(CLK_R_APB0, "r_apb0", PARENT("clk_24m"), CMU_NO_REG, no_gates, 1, 1),
#else
	FPCLK_FIXED_FACTOR(CLK_R_APB0, "r_apb0", PARENT("r_ahb"), CMU_NO_REG, no_gates, 1, 2),
#endif
	FPCLK_FIXED_FACTOR(CLK_R_APB1, "r_apb1", PARENT("clk_24m"), CMU_NO_REG, no_gates, 1, 1),
	FPCLK(CLK_R_I2C0,  "r_i2c0",  PARENT("r_apb0"), CLK_R_I2C0_REG,  apb_gates, 0, 0),
	FPCLK(CLK_R_I2C1,  "r_i2c1",  PARENT("r_apb0"), CLK_R_I2C1_REG,  apb_gates, 0, 0),
	FPCLK(CLK_R_XPWM0, "r_xpwm0", PARENT("r_ahb"), CLK_R_XPWM0_REG, ahb_gates, 0, 0),
	FPCLK(CLK_R_XPWM1, "r_xpwm1", PARENT("r_ahb"), CLK_R_XPWM1_REG, ahb_gates, 0, 0),
	FPCLK(CLK_R_XPWM2, "r_xpwm2", PARENT("r_ahb"), CLK_R_XPWM2_REG, ahb_gates, 0, 0),
	FPCLK(CLK_R_XPWM3, "r_xpwm3", PARENT("r_ahb"), CLK_R_XPWM3_REG, ahb_gates, 0, 0),
};
const unsigned int aic_rtss_fixed_parent_clk_cfg_num = ARRAY_SIZE(aic_rtss_fixed_parent_clk_cfg);

/* ---- Multi parent clocks ---- */

const struct multi_parent_clk_cfg aic_multi_parent_clk_cfg[] = {
	MPCLK(CLK_AXI,  "axi", bus_src_sels, CLK_AXI_REG, no_gates, 12, 1, bus_div),
#ifndef CONFIG_CLK_ARTINCHIP_V30
	MPCLK(CLK_AXI1, "axi1", axi1_src_sels, CLK_AXI1_REG, pre_mod_gates, 12, 1, axi1_div),
#endif
#ifdef CONFIG_CLK_ARTINCHIP_V31
	MPCLK(CLK_DE,   "de", de_src_sels, CLK_DE_REG, pre_mod_apb_axi_gates, 12, 1, de_div),
#endif
	MPCLK(CLK_AHB,  "ahb", bus_src_sels, CLK_AHB_REG, no_gates, 12, 1, bus_div),
	MPCLK(CLK_AUD_SCLK, "audio_sclk", audio_src_sels,
	      CLK_AUDIO_SCLK_REG, no_gates, 12, 1, no_div),
	MPCLK(CLK_OUT0, "out0", outclk_src_sels, CLK_OUT_REG(0), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT1, "out1", outclk_src_sels, CLK_OUT_REG(1), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT2, "out2", outclk_src_sels, CLK_OUT_REG(2), pre_mod_gates, 12, 2, outclk_div),
	MPCLK(CLK_OUT3, "out3", outclk_src_sels, CLK_OUT_REG(3), pre_mod_gates, 12, 2, outclk_div),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	MPCLK(CLK_PRE_DIV1, "pre_div1", prediv12_src_sels, CLK_PRE_DIV(1),
	      pre_gates, 12, 1, prediv124_div),
	MPCLK(CLK_PRE_DIV2, "pre_div2", prediv12_src_sels, CLK_PRE_DIV(2),
	      pre_gates, 12, 1, prediv124_div),
	MPCLK(CLK_PRE_DIV4, "pre_div4", prediv4_src_sels, CLK_PRE_DIV(4),
	      pre_gates, 12, 1, prediv124_div),
#endif
	MPCLK(CLK_PIX0, "pixclk0", pixclk0_src_sels, CLK_DISP0_PIX_REG,
	      no_gates, 12, 1, pixclk_div),
	MPCLK(CLK_PIX1, "pixclk1", pixclk1_src_sels, CLK_DISP1_PIX_REG,
	      no_gates, 12, 1, pixclk_div),
};
const unsigned int aic_multi_parent_clk_cfg_num = ARRAY_SIZE(aic_multi_parent_clk_cfg);

/* ---- Auth clocks (CPU, WDOG, XSPI) ---- */

const struct auth_clk_cfg aic_auth_clk_cfg[] = {
#ifdef CONFIG_CLK_ARTINCHIP_V31
	AUTHCLK_MUX2(CLK_CPU_SRC, "cpu_src", cpu_src_sels, CLK_CPU0_REG,
		     CLK_WR_CFG_REG, 0xA1C, 20, 12, 16, no_gates, 12, 2,
		     cpu_src_div, CLK_DBG_CPU_REG, 12, cpu_src_mux2),
#else
	AUTHCLK(CLK_CPU_SRC, "cpu_src", cpu_src_sels, CLK_CPU0_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, no_gates, 12, 2, cpu_src_div),
#endif
	AUTHCLK(CLK_CPU0, "cpu0", PARENT("cpu_src"), CLK_CPU0_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, pre1_pre0_mod_gates, 0, 0, cpu_div),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	/* V30 CPU1: only CPU_RSTN (bit24) and CPU_CLK_EN (bit16) */
	AUTHCLK(CLK_CPU1, "cpu1", PARENT("cpu_src"), CLK_CPU1_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, mod_gates, 0, 0, cpu_div),
#else
	/*
	 * V31 CPU1: dual core shares one occ clock, CLK_CPU1 has only
	 * CPU_RSTN (bit24) - no CLK_EN, no SEL/DIV. Rate follows cpu_src.
	 */
	AUTHCLK(CLK_CPU1, "cpu1", PARENT("cpu_src"), CLK_CPU1_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, no_gates, 0, 0, cpu_div),
#endif
	AUTHCLK(CLK_WDOG, "wdog", wdog_src_sels, CLK_WDOG_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, mod_apb_gates, 12, 1, wdog_div),
#ifdef CONFIG_CLK_ARTINCHIP_V30
	AUTHCLK(CLK_XSPI, "xspi", PARENT("pll_fra0"), CLK_XSPI_REG, CLK_WR_CFG_REG,
		0xA1C, 20, 12, 16, pre_mod_ahb_axi_gates, 0, 0, xspi_div),
#endif
};
const unsigned int aic_auth_clk_cfg_num = ARRAY_SIZE(aic_auth_clk_cfg);

/* ---- RTSS auth clocks ---- */

const struct auth_clk_cfg aic_rtss_auth_clk_cfg[] = {
	AUTHCLK_FLAGS(CLK_R_CPU, "r_cpu", r_cpu_src_sels, CLK_R_CPU_REG,
		      CLK_R_WR_CFG_REG, 0xA1C, 20, 12, 16, mod_gates, 12, 2,
		      r_cpu_div, CLK_IS_CRITICAL),
	AUTHCLK(CLK_R_WDOG, "r_wdog", wdog_src_sels, CLK_R_WDOG_REG, CLK_R_WR_CFG_REG,
		0xA1C, 20, 12, 16, mod_apb_gates, 12, 1, wdog_div),
};
const unsigned int aic_rtss_auth_clk_cfg_num = ARRAY_SIZE(aic_rtss_auth_clk_cfg);

/* ---- Display clocks ---- */

const struct disp_clk_cfg aic_clk_disp_mod_cfg[] = {
#ifdef CONFIG_CLK_ARTINCHIP_V31
	DISPCLK(CLK_SCLK0, "disp0_sclk", disp0_src_sels, CLK_DISP0_SCLK_REG,
		0, 6, 0, 0, 0, 0, 0, 0,
		CLK_SET_RATE_PARENT | CLK_SET_RATE_NO_REPARENT),
#else
	DISPCLK(CLK_SCLK0, "disp0_sclk", PARENT("pll_fra2"), CLK_DISP0_SCLK_REG,
		0, 6, 0, 0, 0, 0, 0, 0,
		CLK_SET_RATE_PARENT | CLK_SET_RATE_NO_REPARENT),
#endif
	DISPCLK(CLK_SCLK1, "disp1_sclk", disp1_src_sels, CLK_DISP1_SCLK_REG,
		0, 6, 0, 0, 0, 0, 0, 0,
		CLK_SET_RATE_PARENT | CLK_SET_RATE_NO_REPARENT),
};
const unsigned int aic_clk_disp_mod_cfg_num = ARRAY_SIZE(aic_clk_disp_mod_cfg);

/* ---- Reset signals ---- */

static const struct aic_reset_signal aic_reset_signals_v30[RESET_NUMBER] = {
	[RESET_CPU0]		= {CLK_CPU0_REG,	BIT(24)},
	[RESET_CPU1]		= {CLK_CPU1_REG,	BIT(24)},
	[RESET_WDOG]		= {CLK_WDOG_REG,	BIT(24)},
	[RESET_DDR]		= {CLK_DDR_REG,		BIT(24)},
	[RESET_DMA0]		= {CLK_DMA0_REG,	BIT(24)},
	[RESET_DMA1]		= {CLK_DMA1_REG,	BIT(24)},
#ifdef CONFIG_CLK_ARTINCHIP_V30
	[RESET_DCE]		= {CLK_DCE_REG,		BIT(24)},
	[RESET_CMP]		= {CLK_CMP_REG,		BIT(24)},
#endif
	[RESET_CE]		= {CLK_CE_REG,		BIT(24)},
	[RESET_USB_DEV]		= {CLK_USB_DEV_REG,	BIT(24)},
	[RESET_USBH0]		= {CLK_USBH0_REG,	BIT(24)},
	[RESET_USBH1]		= {CLK_USBH1_REG,	BIT(24)},
	[RESET_USB_PHY0]	= {CLK_USB_PHY0_REG,	BIT(24)},
	[RESET_USB_PHY1]	= {CLK_USB_PHY1_REG,	BIT(24)},
	[RESET_EMAC0]		= {CLK_EMAC0_REG,	BIT(24)},
	[RESET_EMAC1]		= {CLK_EMAC1_REG,	BIT(24)},
	[RESET_MCAN0]		= {CLK_MCAN0_REG,	BIT(24)},
#ifdef CONFIG_CLK_ARTINCHIP_V30
	[RESET_XSPI]		= {CLK_XSPI_REG,	BIT(24)},
#endif
	[RESET_QSPI0]		= {CLK_QSPI_REG(0),	BIT(24)},
	[RESET_QSPI1]		= {CLK_QSPI_REG(1),	BIT(24)},
	[RESET_QSPI2]		= {CLK_QSPI_REG(2),	BIT(24)},
	[RESET_QSPI3]		= {CLK_QSPI_REG(3),	BIT(24)},
	[RESET_SDMC0]		= {CLK_SDMC_REG(0),	BIT(24)},
	[RESET_SDMC1]		= {CLK_SDMC_REG(1),	BIT(24)},
	[RESET_SDMC2]		= {CLK_SDMC_REG(2),	BIT(24)},
	[RESET_PBUS]		= {CLK_PBUS_REG,	BIT(24)},
	[RESET_SPIENC]		= {CLK_SPIENC_REG,	BIT(24)},
	[RESET_PWMCS]		= {CLK_PWMCS_REG,	BIT(24)},
	[RESET_MTOP]		= {CLK_MTOP_REG,	BIT(24)},
	[RESET_I2S0]		= {CLK_I2S_REG(0),	BIT(24)},
	[RESET_I2S1]		= {CLK_I2S_REG(1),	BIT(24)},
	[RESET_I2S2]		= {CLK_I2S_REG(2),	BIT(24)},
	[RESET_SAI]		= {CLK_SAI_REG,		BIT(24)},
	[RESET_AUDIO]		= {CLK_AUDIO_REG,	BIT(24)},
	[RESET_GPIO]		= {CLK_GPIO_REG,	BIT(24)},
	[RESET_UART0]		= {CLK_UART_REG(0),	BIT(24)},
	[RESET_UART1]		= {CLK_UART_REG(1),	BIT(24)},
	[RESET_UART2]		= {CLK_UART_REG(2),	BIT(24)},
	[RESET_UART3]		= {CLK_UART_REG(3),	BIT(24)},
	[RESET_UART4]		= {CLK_UART_REG(4),	BIT(24)},
	[RESET_UART5]		= {CLK_UART_REG(5),	BIT(24)},
	[RESET_UART6]		= {CLK_UART_REG(6),	BIT(24)},
	[RESET_UART7]		= {CLK_UART_REG(7),	BIT(24)},
	[RESET_LCD0]		= {CLK_LCD0_REG,	BIT(24)},
	[RESET_LVDS_TX0]	= {CLK_LVDS_TX0_REG,	BIT(24)},
	[RESET_MIPIDSI_TX0]	= {CLK_MIPIDSI_TX0_REG,	BIT(24)},
	[RESET_MIPI_DPHY0]	= {CLK_MIPI_DPHY0_REG,	BIT(24)},
	[RESET_DVP]		= {CLK_DVP_REG,		BIT(24)},
	[RESET_MIPI_CSI]	= {CLK_MIPI_CSI_REG,	BIT(24)},
	[RESET_MIPI_DPHY1]	= {CLK_MIPI_DPHY1_REG,	BIT(24)},
#ifndef CONFIG_CLK_ARTINCHIP_V30
	[RESET_LVDS_RX]		= {CLK_LVDS_RX_REG,	BIT(24)},
	[RESET_MIPIDSI_RX]	= {CLK_MIPIDSI_RX_REG,	BIT(24)},
	[RESET_MIPIDSI_TX1]	= {CLK_MIPIDSI_TX1_REG,	BIT(24)},
#endif
	[RESET_LCD1]		= {CLK_LCD1_REG,	BIT(24)},
	[RESET_LVDS_TX1]	= {CLK_LVDS_TX1_REG,	BIT(24)},
	[RESET_TVE]		= {CLK_TVE_REG,		BIT(24)},
	[RESET_DE]		= {CLK_DE_REG,		BIT(24)},
	[RESET_GE]		= {CLK_GE_REG,		BIT(24)},
	[RESET_VE]		= {CLK_VE_REG,		BIT(24)},
	[RESET_DIT]		= {CLK_DIT_REG,		BIT(24)},
	[RESET_I2C0]		= {CLK_I2C_REG(0),	BIT(24)},
	[RESET_I2C1]		= {CLK_I2C_REG(1),	BIT(24)},
	[RESET_I2C2]		= {CLK_I2C_REG(2),	BIT(24)},
	[RESET_I2C3]		= {CLK_I2C_REG(3),	BIT(24)},
	[RESET_XPWM0]		= {CLK_XPWM0_3_REG(0),	BIT(24)},
	[RESET_XPWM1]		= {CLK_XPWM0_3_REG(1),	BIT(24)},
	[RESET_XPWM2]		= {CLK_XPWM0_3_REG(2),	BIT(24)},
	[RESET_XPWM3]		= {CLK_XPWM0_3_REG(3),	BIT(24)},
	[RESET_ADCIM]		= {CLK_ADCIM_REG,	BIT(24)},
	[RESET_GPAI]		= {CLK_GPAI_REG,	BIT(24)},
	[RESET_RTP]		= {CLK_RTP_REG,		BIT(24)},
	[RESET_THS]		= {CLK_THS_REG,		BIT(24)},
	[RESET_GPT0]		= {CLK_GPT_REG(0),	BIT(24)},
	[RESET_GPT1]		= {CLK_GPT_REG(1),	BIT(24)},
	[RESET_GPT2]		= {CLK_GPT_REG(2),	BIT(24)},
	[RESET_GPT3]		= {CLK_GPT_REG(3),	BIT(24)},
#ifdef CONFIG_CLK_ARTINCHIP_V30
	[RESET_GPT4]		= {CLK_GPT_REG(4),	BIT(24)},
	[RESET_GPT5]		= {CLK_GPT_REG(5),	BIT(24)},
#endif
	[RESET_LVDS_PHY0]	= {CLK_LVDS_PHY0_REG,	BIT(24)},
	[RESET_LVDS_PHY1]	= {CLK_LVDS_PHY1_REG,	BIT(24)},
#ifndef CONFIG_CLK_ARTINCHIP_V30
	[RESET_EMAC2]		= {CLK_EMAC2_REG,	BIT(24)},
	[RESET_MCAN1]		= {CLK_MCAN1_REG,	BIT(24)},
#endif
	/* PRCM Real-Time system */
	[RESET_R_CPU]		= {CLK_R_CPU_REG,	BIT(24)},
	[RESET_R_WDOG]		= {CLK_R_WDOG_REG,	BIT(24)},
	[RESET_R_DMA]		= {CLK_R_DMA_REG,	BIT(24)},
	[RESET_R_MCAN0]		= {CLK_R_MCAN0_REG,	BIT(24)},
	[RESET_R_MCAN1]		= {CLK_R_MCAN1_REG,	BIT(24)},
	[RESET_R_SPI]		= {CLK_R_SPI_REG,	BIT(24)},
	[RESET_R_GPIO]		= {CLK_R_GPIO_REG,	BIT(24)},
	[RESET_R_UART0]		= {CLK_R_UART0_REG,	BIT(24)},
	[RESET_R_UART1]		= {CLK_R_UART1_REG,	BIT(24)},
	[RESET_R_GTC]		= {CLK_R_GTC_REG,	BIT(24)},
	[RESET_R_I2C0]		= {CLK_R_I2C0_REG,	BIT(24)},
	[RESET_R_I2C1]		= {CLK_R_I2C1_REG,	BIT(24)},
	[RESET_R_XPWM0]		= {CLK_R_XPWM0_REG,	BIT(24)},
	[RESET_R_XPWM1]		= {CLK_R_XPWM1_REG,	BIT(24)},
	[RESET_R_XPWM2]		= {CLK_R_XPWM2_REG,	BIT(24)},
	[RESET_R_XPWM3]		= {CLK_R_XPWM3_REG,	BIT(24)},
	[RESET_R_CIR]		= {CLK_R_CIR_REG,	BIT(24)},
	[RESET_XPWM4]		= {CLK_XPWM4_7_REG(0),	BIT(24)},
	[RESET_XPWM5]		= {CLK_XPWM4_7_REG(1),	BIT(24)},
	[RESET_XPWM6]		= {CLK_XPWM4_7_REG(2),	BIT(24)},
	[RESET_XPWM7]		= {CLK_XPWM4_7_REG(3),	BIT(24)},
};

const struct aic_reset_variant aic_reset_data = {
	.signals = aic_reset_signals_v30,
	.signals_num = ARRAY_SIZE(aic_reset_signals_v30),
};
