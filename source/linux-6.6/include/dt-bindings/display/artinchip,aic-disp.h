/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Device Tree support for ArtInChip SoCs
 *
 * Copyright (C) 2022-2026 ArtInChip Technology Co., Ltd
 */

#ifndef __DT_BINDINGS_DISPLAY_AIC_DISP_H
#define __DT_BINDINGS_DISPLAY_AIC_DISP_H

/* RGB mode */
#define PRGB	0x0
#define SRGB	0x1
#define I8080	0x2
#define SPI	0x3

/*
 * PRGB format
 *
 * "HD" or "LD" specifies which of the 24 pins will be discarded: "HD" means
 * that the highest 6/8 pins of the 24 will be discarded, "LD" means that the
 * lowest 6/8 pins will be discarded.
 */
#define PRGB_24BIT	0x0
#define PRGB_18BIT_LD	0x1
#define PRGB_18BIT_HD	0x2
#define PRGB_16BIT_LD	0x3
#define PRGB_16BIT_HD	0x4

/* SRGB format */
#define SRGB_8BIT	0x0
#define SRGB_6BIT	0x1

/* I8080 format */
#define I8080_RGB565_8BIT		0x0
#define I8080_RGB666_8BIT		0x1
#define I8080_RGB666_9BIT		0x2
#define I8080_RGB666_16BIT_3CYCLE	0x3
#define I8080_RGB666_16BIT_2CYCLE	0x4
#define I8080_RGB565_16BIT		0x5
#define I8080_RGB666_18BIT		0x6
#define I8080_RGB888_24BIT		0x7

/* SPI format */
#define SPI_3LINE_RGB565	0x0
#define SPI_3LINE_RGB666	0x1
#define SPI_3LINE_RGB888	0x2
#define SPI_4LINE_RGB565	0x3
#define SPI_4LINE_RGB666	0x4
#define SPI_4LINE_RGB888	0x5
#define SPI_4SDA_RGB565		0x6
#define SPI_4SDA_RGB666		0x7
#define SPI_4SDA_RGB888		0x8

#define SPI_MODE_NUM		0x3

/* RGB interface pixel clock output phase */
#define DEGREE_0	0x0
#define	DEGREE_90	0x1
#define	DEGREE_180	0x2
#define	DEGREE_270	0x3

/* RGB interface output data sequence */
#define RGB	0x02100210
#define RBG	0x02010201
#define BGR	0x00120012
#define BRG	0x00210021
#define GRB	0x01200120
#define GBR	0x01020102

/* Tearing effect mode */
#define TE_BYPASS	0x0
#define TE_HOLD		0x1
#define TE_AUTO		0x2

/* Dither output color depth */
#define DITHER_RGB565	0x1
#define DITHER_RGB666	0x2

/*
 * DE (Display Engine) port output mode
 *
 * The DE has two output ports (port0 / port1) that can operate in one of
 * the following modes. The mode controls how pixel data is distributed
 * between the two ports, and whether one or two CRTCs are created.
 *
 * - SINGLE:    Each port drives its own panel independently, with separate
 *              timing configurations. Two CRTCs are created, one per port.
 *
 * - MIRROR:    Both ports output the exact same content (clone mode). The
 *              timing configuration must be identical for both ports. A
 *              single CRTC is created, driving both ports.
 *
 * - BONDED:    Both ports work together to drive a single panel (e.g. a
 *              dual-DSI display). Each port is responsible for half of the
 *              horizontal pixels. The pixel clock is the same for both
 *              ports. A single CRTC is created, with hdisplay halved at
 *              the output layer. This mode is used when one data link alone
 *              cannot provide sufficient bandwidth for the panel.
 *
 * - SPLIT:     Two independent panels of the same model, each displaying
 *              half of a large framebuffer (left/right). A single CRTC is
 *              created for the combined display（e.g. two 1024x600 LVDS
 *              screens together presenting a 2048x600 framebuffer).
 *
 * - DUAL_LVDS: Dual-Link LVDS mode. Port0 outputs even column pixels,
 *              port1 outputs odd column pixels. This follows the LVDS
 *              dual-link odd/even pixel interleaving standard.
 */
#define DE_PORT_MODE_SINGLE	0x0	/* Single link, independent display per port */
#define DE_PORT_MODE_MIRROR	0x1	/* Mirror mode, clone output on both ports */
#define DE_PORT_MODE_BONDED	0x2	/* Bonded mode, single panel via two ports */
#define DE_PORT_MODE_SPLIT	0x12	/* Split display, dual panels left/right */
#define DE_PORT_MODE_DUAL_LVDS	0x3	/* Dual-Link LVDS, even/odd pixel split */

#define DE_CSC_BT601_LIMIT	0
#define DE_CSC_BT709_LIMIT	1
#define DE_CSC_BT601_FULL	2
#define DE_CSC_BT709_FULL	3

#endif /* __DT_BINDINGS_DISPLAY_AIC_DISP_H */
