/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: aic-mpp version
 */

#ifndef MPP_VERSION_H
#define MPP_VERSION_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MPP_VERSION_TAG
#define MPP_VERSION_TAG		"V1.0.0"
#endif

#ifndef MPP_VERSION_BRANCH
#define MPP_VERSION_BRANCH	"luban-dev"
#endif

#ifndef MPP_VERSION_DATE
#define MPP_VERSION_DATE	"2026-09-10"
#endif

/* Never put a real-looking commit id here: a released tree that lost its git
 * history would print it as if it described the code it was built from. */
#ifndef MPP_VERSION_COMMIT
#define MPP_VERSION_COMMIT	"unknown"
#endif


#define MPP_VERSION_STRING \
	"[mpp]version: " MPP_VERSION_TAG " (" MPP_VERSION_BRANCH "" MPP_VERSION_COMMIT ") " MPP_VERSION_DATE

static inline void mpp_log_version(void)
{
	printf("%s\n", MPP_VERSION_STRING);
}

#ifdef __cplusplus
}
#endif

#endif /* MPP_VERSION_H */
