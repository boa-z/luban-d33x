/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Remote processor driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef __RPMSG_AIC_H__
#define __RPMSG_AIC_H__

#define RPMSG_CMD_DEF(m, c)	((m) << 8 | (c))
#define RPMSG_IS_USER(cmd)	((cmd) >> 8 == 0xAA || (cmd) >> 8 == 0x55)

/* Common command */

#define RPMSG_CMD_ACK               RPMSG_CMD_DEF('a', 0) /* Acknowledgement */
#define RPMSG_CMD_NACK              RPMSG_CMD_DEF('a', 1) /* Negative Ack */
#define RPMSG_CMD_IS_IDLE           RPMSG_CMD_DEF('a', 2)
#define RPMSG_CMD_PRE_STANDBY       RPMSG_CMD_DEF('a', 3) /* Prepare to standby */
#define RPMSG_CMD_SYS_RDY           RPMSG_CMD_DEF('a', 4) /* System is ready */
#define RPMSG_CMD_SLEEP_MODES       RPMSG_CMD_DEF('a', 5) /* Supported modes, one dword bitmap */

/* Only in APP environment */
#define RPMSG_CMD_GMAC_PARAMS       RPMSG_CMD_DEF('e', 5) /* pass params to SPSS */
#define RPMSG_CMD_DDR_RDY           RPMSG_CMD_DEF('e', 6) /* DDR is ready */
#define RPMSG_CMD_REQ_STANDBY       RPMSG_CMD_DEF('e', 9) /* Request to enter standby */

/*
 * Sleep modes, shallow to deep. The value is the framework's own mode number,
 * so it is also the mode's bit in the RPMSG_CMD_SLEEP_MODES bitmap and the low
 * byte of its RPMSG_CMD_REQ_* command. The names are this side's: NORMAL and
 * DEEP sit on the framework's DEEP and STANDBY.
 */
#define RPMSG_PM_MODE_NONE          0
#define RPMSG_PM_MODE_IDLE          1
#define RPMSG_PM_MODE_LIGHT         2
#define RPMSG_PM_MODE_NORMAL        3
#define RPMSG_PM_MODE_DEEP          4
#define RPMSG_PM_MODE_MAX           5
#define RPMSG_PM_MODE_BIT(m)        (1u << (m))

/* RTSS is receiver */
#define RPMSG_CMD_REQ_IDLE          RPMSG_CMD_DEF('r', RPMSG_PM_MODE_IDLE) /* Request to enter idle */
#define RPMSG_CMD_REQ_LIGHTSLEEP    RPMSG_CMD_DEF('r', RPMSG_PM_MODE_LIGHT) /* Request to enter light sleep */
#define RPMSG_CMD_REQ_NORMALSLEEP   RPMSG_CMD_DEF('r', RPMSG_PM_MODE_NORMAL) /* Request to enter normal sleep */
#define RPMSG_CMD_REQ_DEEPSLEEP     RPMSG_CMD_DEF('r', RPMSG_PM_MODE_DEEP) /* Request to enter deep sleep */
#define RPMSG_CMD_QUERY_SLEEP       RPMSG_CMD_DEF('r', 5) /* Query the supported sleep modes */

struct aic_rpmsg {
	unsigned short cmd;
	unsigned char  seq;
	unsigned char  len;	/* length of data[], unit: dword */
	unsigned int   data[];	/* length varies according to the scene */
};

#define AIC_RPMSG_REAL_SIZE(data_len)	(4 + (data_len) * 4)

#endif
