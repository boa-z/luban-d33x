// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef CAPTURE_PROGRESS_H
#define CAPTURE_PROGRESS_H
#include "capture_buffer.h"
/* Exclusive shutdown owner only, after producer quiescence, successful plane
 * disable and borrowed-frame return. fd MUST be O_NONBLOCK and streaming.
 * No model, display or media I/O. Does not return outstanding state=2 borrows.
 * Success: an index personally QBUF'ed by this invocation was subsequently
 * DQBUF'ed and returned again. Old DONE/readiness/sequence alone cannot pass.
 * Deadline bounds userspace retries, not a noncompliant blocking driver ioctl.
 * This is observed progress, NOT atomic driver stop or starvation prevention. */
struct capture_progress_result {
 unsigned dequeued, requeued, index, generation;
 unsigned long long elapsed_us;
};
#define CAPTURE_PROGRESS_TIMEOUT_MS 500
int capture_progress_wait(struct capture_buffer_pool *, unsigned timeout_ms,
                          struct capture_progress_result *);
#endif
