// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef CAPTURE_BUFFER_H
#define CAPTURE_BUFFER_H
#include <stdint.h>
#include <stdatomic.h>
#include <sys/time.h>
/* V4L2 multi-plane MMAP queue ownership only, no model/display dependency.
 * Caller owns configured nonblocking fd and mapped planes. Init before queueing,
 * destroy/reset only after streamoff and all display/capture users drained.
 * release initially queues an unqueued buffer or returns a borrowed one; failed
 * QBUF retains ownership. acquire borrows index until release/streamoff. Caller
 * must not release while CPU/DMA/display still uses it. Distinct indices may be
 * returned by display thread; same-index operations are externally serialized.
 * acquire: 0 borrowed, 1 stopped/no data (per wait policy), -1 fatal.
 * Driver timestamps retain their original clock domain; no synthetic stamp. */
#define CAPTURE_BUFFER_MAX 32
struct capture_buffer_pool {int fd;unsigned count,planes;atomic_uchar state[CAPTURE_BUFFER_MAX];};
struct capture_sample {unsigned index,sequence;struct timeval timestamp;};
int capture_buffer_init(struct capture_buffer_pool *,int,unsigned,unsigned);
int capture_buffer_acquire(struct capture_buffer_pool *,struct capture_sample *,int (*)(void *),void *);
int capture_buffer_release(struct capture_buffer_pool *,unsigned);
/* Shutdown only: all CPU/display consumers joined and scanout disabled first.
 * Return borrowed buffers before STREAMOFF; preserve failed QBUF ownership.
 * Does not queue unused slots (e.g. rotation destination) or double-queue. */
int capture_buffer_requeue_borrowed(struct capture_buffer_pool *);
#endif
