// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef CAPTURE_WAIT_H
#define CAPTURE_WAIT_H
/* fd is capture-only, O_NONBLOCK, owned by caller until its thread is joined.
 * state: +1 running, 0 stop, -1 fatal; called between waits, never in a signal.
 * return: 0 dequeued, +1 stopped (buffer untouched), -1 hard failure.
 * 50ms polling bounds idle stop/fatal observation, not kernel scheduling or
 * unrelated driver ioctls. No close/cancel of another thread's descriptor. */
struct v4l2_buffer;
int capture_dequeue(int fd,struct v4l2_buffer *,int (*state)(void *),void *);
#endif
