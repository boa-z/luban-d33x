/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Definitions for the ArtinChip Graphic Engine driver
 *
 * Copyright (C) 2026 ArtinChip Technology Co., Ltd.
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef __ARTINCHIP_ARTVG_H_
#define __ARTINCHIP_ARTVG_H_

#include <linux/ioctl.h>
#include "mpp_types.h"

#if defined(__cplusplus)
extern "C" {
#endif

#define ARTVG_REQ_EDGE   (1U << 0)
#define ARTVG_REQ_DITHER (1U << 1)
#define ARTVG_REQ_FILTER (1U << 2)

struct artvg_submit_info {
	unsigned long long cmd_buf;
	unsigned int cmd_len;
	unsigned int batch_id;
	unsigned int flags;
	unsigned int edge_buffer_size;
};

/* VG IOCTL commands */
#define IOC_TYPE_VG                'V'

#define IOC_VG_VERSION             _IOR(IOC_TYPE_VG, 0x00, unsigned int)
#define IOC_VG_SYNC_BATCH          _IOW(IOC_TYPE_VG, 0x16, unsigned int)
#define IOC_VG_SUBMIT              _IOWR(IOC_TYPE_VG, 0x17, struct artvg_submit_info)
#define IOC_VG_GET_BATCH           _IOR(IOC_TYPE_VG, 0x18, unsigned int)
#define IOC_VG_ALLOC_EDGE_BUF      _IOWR(IOC_TYPE_VG, 0x19, unsigned int)
#define IOC_VG_FREE_EDGE_BUF       _IO(IOC_TYPE_VG, 0x1A)
#define IOC_VG_MAP_BUF             _IOWR(IOC_TYPE_VG, 0x1B, struct mpp_buf)
#define IOC_VG_UNMAP_BUF           _IOW(IOC_TYPE_VG, 0x1C, struct mpp_buf)

#if defined(__cplusplus)
}
#endif

#endif /* __ARTINCHIP_ARTVG_H_ */

