/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  weihui.xu <weihui.xu@artinchip.com>
 */

#ifndef __DT_BINDINGS_AIC_RESET_V30_H
#define __DT_BINDINGS_AIC_RESET_V30_H

#define RESET_CPU0		0
#define RESET_CPU1		1
#define RESET_WDOG		2
#define RESET_XSPI		3
#define RESET_AUTH_NUM		4

#define RESET_DDR		RESET_AUTH_NUM
#define RESET_DMA0		5
#define RESET_DMA1		6
#define RESET_DCE		7
#define RESET_CE		8
#define RESET_USB_DEV		9
#define RESET_USBH0		10
#define RESET_USBH1		11
#define RESET_USB_PHY0		12
#define RESET_USB_PHY1		13
#define RESET_LVDS_PHY1		14
#define RESET_EMAC0		15
#define RESET_EMAC1		16
/* V30 alias */
#define RESET_GMAC0		RESET_EMAC0
#define RESET_GMAC1		RESET_EMAC1
#define RESET_MCAN0		17
/* V30 alias */
#define RESET_CANFD		RESET_MCAN0
#define RESET_QSPI0		18
#define RESET_QSPI1		19
#define RESET_QSPI2		20
#define RESET_QSPI3		21
#define RESET_SDMC0		22
#define RESET_SDMC1		23
#define RESET_SDMC2		24
#define RESET_PBUS		25
#define RESET_SPIENC		26
#define RESET_PWMCS		27
#define RESET_MTOP		28
#define RESET_I2S0		29
#define RESET_I2S1		30
#define RESET_I2S2		31
#define RESET_SAI		32
#define RESET_AUDIO		33
#define RESET_GPIO		34
#define RESET_UART0		35
#define RESET_UART1		36
#define RESET_UART2		37
#define RESET_UART3		38
#define RESET_UART4		39
#define RESET_UART5		40
#define RESET_UART6		41
#define RESET_UART7		42
#define RESET_LCD0		43
#define RESET_LVDS_TX0		44
#define RESET_MIPIDSI_TX0	45
#define RESET_MIPI_DPHY0	46
#define RESET_DVP		47
#define RESET_MIPI_CSI		48
#define RESET_MIPI_DPHY1	49
#define RESET_LCD1		50
#define RESET_LVDS_TX1		51
#define RESET_TVE		52
#define RESET_DE		53
#define RESET_GE		54
/* CMU V31 config resets the "artvg" unit */
#define RESET_ARTVG		RESET_GE
#define RESET_VE		55
#define RESET_DIT		56
#define RESET_I2C0		57
#define RESET_I2C1		58
#define RESET_I2C2		59
#define RESET_I2C3		60
#define RESET_XPWM0		61
#define RESET_XPWM1		62
#define RESET_XPWM2		63
#define RESET_XPWM3		64
#define RESET_ADCIM		65
#define RESET_GPAI		66
#define RESET_RTP		67
#define RESET_THS		68
#define RESET_CIR		69
#define RESET_CMP		70
#define RESET_GPT0		71
#define RESET_GPT1		72
#define RESET_GPT2		73
#define RESET_GPT3		74
#define RESET_GPT4		75
#define RESET_GPT5		76
#define RESET_LVDS_PHY0		77
#define RESET_MIPIDSI_TX1	78
#define RESET_LVDS_RX		79
#define RESET_MIPIDSI_RX	80
#define RESET_XPWM4		81
#define RESET_XPWM5		82
#define RESET_XPWM6		83
#define RESET_XPWM7		84
#ifndef CONFIG_CLK_ARTINCHIP_V30
#define RESET_EMAC2		103
#define RESET_MCAN1		104
#endif

/*PRCM Real_Time system*/
#define RST_CROSS_ZONE		85
#define RESET_R_CPU		86
#define RESET_R_WDOG		87
#define RESET_R_AUTH_NUM	88
#define RESET_R_DMA		RESET_R_AUTH_NUM
#define RESET_R_MCAN0		89
#define RESET_R_MCAN1		90
/* V30 backward-compatible alias */
#define RESET_R_CANFD0		RESET_R_MCAN0
#define RESET_R_CANFD1		RESET_R_MCAN1
#define RESET_R_SPI		91
#define RESET_R_GPIO		92
#define RESET_R_UART0		93
#define RESET_R_UART1		94
#define RESET_R_GTC		95
#define RESET_R_I2C0		96
#define RESET_R_I2C1		97
#define RESET_R_XPWM0		98
#define RESET_R_XPWM1		99
#define RESET_R_XPWM2		100
#define RESET_R_XPWM3		101
#define RESET_R_CIR		102
#define RESET_R_END		103

#define RESET_NUMBER		105

/* standby & printer subsysterm */

#endif /* __DT_BINDINGS_AIC_RESET_V30_H */
