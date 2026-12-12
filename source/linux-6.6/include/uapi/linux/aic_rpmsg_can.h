/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  yiguan.xu <yiguan.xu@artinchip.com>
 */

/*
 * AIC rpmsg CAN protocol, shared with RTSS.
 * Keep in sync with packages/artinchip/rpmsg/can/rpmsg_can.h.
 */

#ifndef _UAPI_AIC_RPMSG_CAN_H_
#define _UAPI_AIC_RPMSG_CAN_H_

/* Type compatibility: Linux uapi (kernel/user-space) vs RT bare-metal SDK */
#if defined(__KERNEL__) || defined(__linux__)
#  include <linux/types.h>
#else
#  include <stdint.h>
typedef uint8_t  __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef uint64_t __u64;
#endif

#define RPMSG_CAN_NAME		"rpmsg-can"

/* Max rpmsg payload */
#define RPMSG_CAN_MSG_MAX	496U

/* Channel ids */
#define RPMSG_CAN_CH_RMCAN0	0		/* rtss r_mcan0 @ 0x012C0000 */
#define RPMSG_CAN_CH_RMCAN1	1		/* rtss r_mcan1 @ 0x012C1000 */
#define RPMSG_CAN_CH_MAX	2

/* Frame flags */
#define RPMSG_CAN_FLAG_EXT	(1 << 0)	/* extended 29-bit id */
#define RPMSG_CAN_FLAG_RTR	(1 << 1)	/* remote transmission request */
#define RPMSG_CAN_FLAG_FDF	(1 << 2)	/* CAN FD frame (len can be > 8) */
#define RPMSG_CAN_FLAG_BRS	(1 << 3)	/* bit rate switch (FD) */
#define RPMSG_CAN_FLAG_ESI	(1 << 4)	/* error state indicator (FD) */
#define RPMSG_CAN_FLAG_TS	(1 << 5)	/* timestamp valid */

/* Message types */
enum {
	RPMSG_CAN_MSG_DATA	= 0,	/* RT<->Linux: CAN data frame(s) */
	RPMSG_CAN_MSG_CFG	= 1,	/* Linux -> RT: configure controller */
	RPMSG_CAN_MSG_STATUS	= 2,	/* RT -> Linux: statistics/bus state */
	RPMSG_CAN_MSG_ACK	= 3,	/* RT -> Linux: reply of each CFG */
};

/* One CAN frame */
struct rpmsg_can_frame {
	__u32	can_id;		/* 11/29-bit id (no EFF/RTR/ERR flags) */
	__u8	len;		/* payload length: 0-8 classic / 0-64 FD */
	__u8	flags;		/* RPMSG_CAN_FLAG_* (incl. TS) */
	__u16	__res;
	__u64	timestamp;	/* M_CAN TSU, unit ns; valid if TS set */
	__u8	data[];		/* payload of len bytes */
} __attribute__((packed, aligned(4)));

/* Headers/sizes of structs used in a batch */
#define RPMSG_CAN_FRAME_HDR	sizeof(struct rpmsg_can_frame)	/* 16 */
#define RPMSG_CAN_FRAME_SIZE(len) \
	(((RPMSG_CAN_FRAME_HDR + (len) + 3U) & ~3U))
#define RPMSG_CAN_MAX_BATCH	8	/* upper bound of frames/message */

/* Batch message flags */
#define RPMSG_CAN_MSG_FLAG_TS	0x01	/* all frames carry valid timestamps */

/* DATA batch message */
struct rpmsg_can_msg {
	__u8	type;		/* RPMSG_CAN_MSG_DATA */
	__u8	count;		/* number of frames (1..RPMSG_CAN_MAX_BATCH) */
	__u8	flags;		/* RPMSG_CAN_MSG_FLAG_* */
	__u8	__pad;
	__u16	channel;	/* RPMSG_CAN_CH_* */
	__u16	__res;
	struct rpmsg_can_frame frames[]; /* count frames */
} __attribute__((packed, aligned(4)));

/* CFG flags */
#define RPMSG_CAN_CFG_LOOPBACK	(1 << 0)	/* CAN_CTRLMODE_LOOPBACK   */
#define RPMSG_CAN_CFG_LISTEN	(1 << 1)	/* CAN_CTRLMODE_LISTENONLY */
#define RPMSG_CAN_CFG_ONESHOT	(1 << 2)	/* CAN_CTRLMODE_ONE_SHOT   */

/* CFG message */
struct rpmsg_can_cfg {
	__u8	type;		/* RPMSG_CAN_MSG_CFG */
	__u8	mode;		/* 0 = classic only, 1 = CAN-FD, 2 = auto */
	__u8	seq;		/* sequence number echoed in ACK */
	__u8	flags;		/* RPMSG_CAN_CFG_* */
	__u16	channel;	/* RPMSG_CAN_CH_* */
	__u16	bitrate;	/* nominal bitrate, unit kbps */
	__u16	data_bitrate;	/* FD data phase bitrate, kbps; 0 = same */
	__u32	can_id;		/* acceptance filter id; 0 = accept all */
	__u32	can_mask;	/* acceptance filter mask; 0 = accept all */
	__u16	mtu;		/* 16 (classic) or 72 (FD): mirror of IfConf */
	__u16	__res;
} __attribute__((packed, aligned(4)));

/* STATUS/ACK message */
struct rpmsg_can_status {
	__u8	type;		/* RPMSG_CAN_MSG_STATUS or RPMSG_CAN_MSG_ACK */
	__u8	seq;		/* ACK: echoes CFG seq; STATUS: 0 */
	__u8	err_state;	/* CAN state or ACK result */
	__u8	event;		/* bus-off event */
	__u16	channel;	/* RPMSG_CAN_CH_* */
	__u16	__res;
	__u32	rx_cnt;		/* received frames, cumulative */
	__u32	tx_cnt;		/* transmitted frames, cumulative */
	__u32	rx_drop;	/* dropped frames (vring full / fifo full) */
	__u32	err_cnt;	/* bus error counter */
} __attribute__((packed, aligned(4)));

#endif /* _UAPI_AIC_RPMSG_CAN_H_ */
