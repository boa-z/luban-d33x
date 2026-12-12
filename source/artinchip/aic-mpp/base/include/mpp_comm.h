/*
 * Copyright (c) 2022-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <che.jiang@artinchip.com>
 * Desc: mpp common interface
 */

#ifndef MPP_COMM_H
#define MPP_COMM_H

/* Absolute difference between x and y */
#define MPP_ABS(x, y)            ((x) > (y) ? (x) - (y) : (y) - (x))
#define MPP_SWAP(type, a, b) \
    do { \
        type tmp = (b); (b) = (a); (a) = tmp; \
    } while (0)

#define MPP_UNUSED(x)            ((void)(x))

/* Math */
#define MPP_DIV_ROUND_UP(n, d)   (((n) + (d) - 1) / (d))

/* Align value up/down to the nearest multiple of align, align must be power of 2 */
#define MPP_ALIGN_UP(x, align)   (((x) + (align) - 1) & ~((align) - 1))
#define MPP_ALIGN_DOWN(x, align) ((x) & ~((align) - 1))
#define MPP_IS_ALIGNED(x, align) (((x) & ((align) - 1)) == 0)

/* Bit */
#define MPP_BIT(nr)              (1UL << (nr))
#define MPP_BIT_MASK(nr)         (MPP_BIT(nr) - 1)

/* Structure */
#define MPP_ARRAY_ELEMS(a)       (sizeof(a) / sizeof((a)[0]))

#define MPP_OFFSET_OF(type, member) \
    __builtin_offsetof(type, member)

/* Get the containing struct pointer from a member pointer, e.g. list node */
#define MPP_CONTAINER_OF(ptr, type, member) \
	((type *)((char *)(ptr) - MPP_OFFSET_OF(type, member)))

#endif
