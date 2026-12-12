/* SPDX-License-Identifier: GPL-2.0-only OR .*/
/*
 * Copyright (C) 2024 ArtInChip Technology Co.,Ltd.
 * Author: Xindong Hu <xindong.hu@artinchip.com>
 */

#ifndef __DT_BINDINGS_AIC_DMA_V30_H
#define __DT_BINDINGS_AIC_DMA_V30_H

/* task config1 */
#define SRC_PORT_BITSHIFT	0
#define SRC_BURST_BITSHIFT	7
#define SRC_TYPE_BITSHIFT	9
#define SRC_WIDTH_BITSHIFT	12
#define DST_PORT_BITSHIFT	16
#define DST_BURST_BITSHIFT	23
#define DST_TYPE_BITSHIFT	25
#define DST_WIDTH_BITSHIFT	28

#define NR_CHANS	4
#define NR_VCHANS	120
#define NR_PORTS	120

/* DMA ID */
#define DMA_SRAM         0
#define DMA_DRAM         1

#define DMA_R_XPWM0	     2
#define DMA_R_XPWM1      3
#define DMA_R_XPWM2      4
#define DMA_R_XPWM3      5

#define DMA_R_I2C0	     6
#define DMA_R_I2C1	     7

#define DMA_R_UART0      8
#define DMA_R_UART1      9

#define DMA_R_CANFD0_00     10
#define DMA_R_CANFD0_01     11
#define DMA_R_CANFD0_02     12
#define DMA_R_CANFD0_03     13
#define DMA_R_CANFD0_04     14

#define DMA_R_CANFD1_00     15
#define DMA_R_CANFD1_01     16
#define DMA_R_CANFD1_02     17
#define DMA_R_CANFD1_03     18
#define DMA_R_CANFD1_04     19

#define DMA_R_SPI           20

#define DMA_CANFD0_00     23
#define DMA_CANFD0_01     24
#define DMA_CANFD0_02     25
#define DMA_CANFD0_03     26
#define DMA_CANFD0_04     27

#define DMA_CANFD1_00     28
#define DMA_CANFD1_01     29
#define DMA_CANFD1_02     30
#define DMA_CANFD1_03     31
#define DMA_CANFD1_04     32

#define DMA_I2C0         33
#define DMA_I2C1         34
#define DMA_I2C2         35
#define DMA_I2C3         36

#define DMA_UART0        37
#define DMA_UART1        38
#define DMA_UART2        39
#define DMA_UART3        40
#define DMA_UART4        41
#define DMA_UART5        42
#define DMA_UART6        43
#define DMA_UART7        44

#define DMA_PBUS         45

#define DMA_SPI0         49
#define DMA_SPI1         50
#define DMA_SPI2         51
#define DMA_SPI3         52

#define DMA_XPWM0	     56
#define DMA_XPWM1	     57
#define DMA_XPWM2        58
#define DMA_XPWM3        59
#define DMA_XPWM4        60
#define DMA_XPWM5        61
#define DMA_XPWM6        62
#define DMA_XPWM7        63

#define DMA_EPWM0        64
#define DMA_EPWM1        65
#define DMA_EPWM2        66
#define DMA_EPWM3        67
#define DMA_EPWM4        68
#define DMA_EPWM5        69

#define DMA_RTP          79


#define DMA_GPAI0        80
#define DMA_GPAI1        81
#define DMA_GPAI2        82
#define DMA_GPAI3        83
#define DMA_GPAI4        84
#define DMA_GPAI5        85
#define DMA_GPAI6        86
#define DMA_GPAI7        87
#define DMA_GPAI8        88
#define DMA_GPAI9        89
#define DMA_GPAI10       90
#define DMA_GPAI11       91
#define DMA_GPAI12       92
#define DMA_GPAI13       93
#define DMA_GPAI14       94
#define DMA_GPAI15       95
#define DMA_GPAI16       96
#define DMA_GPAI17       97
#define DMA_GPAI18       98
#define DMA_GPAI19       99

#define DMA_AUDIO_DMIC   111
#define DMA_AUDIO_ADC    112

#define DMA_I2S0         113
#define DMA_I2S1         114
#define DMA_I2S2         115
#define DMA_SAI0         116
#define DMA_SAI1         117
#define DMA_SAI2         118
#define DMA_SAI3         119

#define DMA_CAP0         120
#define DMA_CAP1         122
#define DMA_CAP2         123

#define AIC_DMA_PORTS    124
#endif
