/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  weihui.xu <weihui.xu@artinchip.com>
 *
 * Device Tree support for ArtInChip SoCs
 */

#ifndef __DT_BINDINGS_CLOCK_AIC_CMU_V30_H
#define __DT_BINDINGS_CLOCK_AIC_CMU_V30_H

/* Fixed rate clock */
#define CLK_24M					0
#define CLK_32K					1
#define CLK_OUT0				2
#define CLK_OUT1				3
#define CLK_OUT2				4
#define CLK_OUT3				5
#define CLK_AXI					6
#define CLK_AHB					7
#define CLK_APB					8
#define CLK_CPU0				9
#define CLK_CPU1				10
#define CLK_WDOG				11
#define CLK_DDR					12
#define CLK_DDR_PHY				13
#define CLK_PIX0				14
#define CLK_SCLK0				15
#define CLK_PIX1				16
#define CLK_SCLK1				17
#define CLK_AUD_SCLK				18
#define CLK_DMA0				19
#define CLK_DMA1				20
#define CLK_DCE					21
#define CLK_CE					22
#define CLK_USB_DEV				23
#define CLK_USBH0				24
#define CLK_USBH1				25
#define CLK_USB_FS_DR				26
#if defined(CONFIG_CLK_ARTINCHIP_V30)
#define CLK_PRE_DIV0				27
#define CLK_PRE_DIV1				28
#define CLK_PRE_DIV2				29
#define CLK_PRE_DIV3				30
#define CLK_PRE_DIV4				31
#define CLK_PRE_DIV5				32
#define CLK_PRE_DIV6				33
#define CLK_PRE_DIV7				34
#endif
#define CLK_DM					35
#define CLK_USB_PHY0				36
#define CLK_USB_PHY1				37
#define CLK_EMAC0				38
#define CLK_EMAC1				39
/* V30 alias */
#define CLK_GMAC0				CLK_EMAC0
#define CLK_GMAC1				CLK_EMAC1
#define CLK_MCAN0				40
/* V30 alias */
#define CLK_CANFD				CLK_MCAN0
#define CLK_XSPI				41
#define CLK_QSPI0				42
#define CLK_QSPI1				43
#define CLK_QSPI2				44
#define CLK_QSPI3				45
#define CLK_SDMC0				46
#define CLK_SDMC1				47
#define CLK_SDMC2				48
#define CLK_PBUS				49
#define CLK_SYSCFG				50
#define CLK_SPIENC				51
#define CLK_PWMCS				52
#define CLK_MTOP				53
#define CLK_I2S0				54
#define CLK_I2S1				55
#define CLK_I2S2				56
#define CLK_SAI					57
#define CLK_AUDIO				58
#define CLK_GPIO				59
#define CLK_UART0				60
#define CLK_UART1				61
#define CLK_UART2				62
#define CLK_UART3				63
#define CLK_UART4				64
#define CLK_UART5				65
#define CLK_UART6				66
#define CLK_UART7				67
#define CLK_LCD0				68
#define CLK_LVDS_TX0				69
#define CLK_MIPIDSI_TX0				70
#define CLK_MIPI_DPHY0				71
#define CLK_DVP					72
#define CLK_MIPI_CSI				73
#define CLK_MIPI_DPHY1				74
#define CLK_LCD1				75
#define CLK_LVDS_TX1				76
#define CLK_TVE					77
#define CLK_DE					78
#define CLK_GE					79
/* CMU V31 config registers this clock as "artvg" */
#define CLK_ARTVG				CLK_GE
#define CLK_VE					80
#define CLK_DIT					81
#define CLK_SID					82
#define CLK_I2C0				83
#define CLK_I2C1				84
#define CLK_I2C2				85
#define CLK_XPWM0				86
#define CLK_XPWM1				87
#define CLK_XPWM2				88
#define CLK_XPWM3				89
#define CLK_ADCIM				90
#define CLK_GPAI				91
#define CLK_RTP					92
#define CLK_CIR					93
#define CLK_THS					94
#define CLK_CMP					95
#define CLK_GPT0				96
#define CLK_GPT1				97
#define CLK_GPT2				98
#define CLK_GPT3				99
#define CLK_GPT4				100
#define CLK_GPT5				101

/* clk-dpll */
#define CLK_DPLL0				102
#define CLK_DPLL1				103
#define CLK_DPLL2				104
#define CLK_DPLL3				105
#define CLK_DPLL4				106

/* clk-pll_fra */
#define CLK_PLL_FRA0				107
#define CLK_PLL_FRA1				108
#define CLK_PLL_FRA2				109
#define CLK_PLL_FRA3				110
#define CLK_PLL_INT0				111
#define CLK_PLL_INT1				112

/* PLL working mode, selected by the CMU node's "aic,pll-modes" property */
#define AIC_PLL_MODE_FRA			1
#define AIC_PLL_MODE_SDM			2

/* PRCM Real-Time system clk */
#define CLK_R_AXI				113
#define CLK_R_AHB				114
#define CLK_R_APB0				115
#define CLK_R_APB1				116
#define CLK_R_CPU				117
#define CLK_R_PRE_DIV				118
#define CLK_R_WDOG				119
#define CLK_R_DMA				120
#define CLK_R_MCAN0				121
#define CLK_R_MCAN1				122
/* V30 backward-compatible alias */
#define CLK_R_CANFD0				CLK_R_MCAN0
#define CLK_R_CANFD1				CLK_R_MCAN1
#define CLK_R_SPI				123
#define CLK_R_GPIO				124
#define CLK_R_UART0				125
#define CLK_R_UART1				126
#define CLK_R_RTC				127
#define CLK_R_GTC				128
#define CLK_R_I2C0				129
#define CLK_R_I2C1				130
#define CLK_R_XPWM0				131
#define CLK_R_XPWM1				132
#define CLK_R_XPWM2				133
#define CLK_R_XPWM3				134
#define CLK_R_CIR				135
#define CLK_R_DPLL				136
#define CLK_R_PLL_INT				137

#define CLK_DVP_SAMPLE				138
#define CLK_CPU_SRC				139
#define CLK_DISP0_SCLK_DIV_3P5			140
#define CLK_DISP1_SCLK_DIV_3P5			141
#define CLK_I2C3				142
#define CLK_LVDS_PHY0				143
#define CLK_AXI1                		144
#define CLK_MIPIDSI_TX1         		145
#define CLK_LVDS_RX				146
#define CLK_MIPIDSI_RX				147
#define CLK_XPWM4				148
#define CLK_XPWM5				149
#define CLK_XPWM6				150
#define CLK_XPWM7				151
#ifndef CONFIG_CLK_ARTINCHIP_V30
#define CLK_EMAC2				152
#define CLK_MCAN1				153
#endif
#define CLK_LVDS_PHY1				154
#define CLK_TVE_HD				155

#define AIC_CLK_END				156

#endif
/* __DT_BINDINGS_AIC_CMU_V30_H */
