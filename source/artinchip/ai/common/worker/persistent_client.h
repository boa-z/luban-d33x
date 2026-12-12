// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef PERSISTENT_CLIENT_H
#define PERSISTENT_CLIENT_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
/* One serialized requester. start/stop require quiescence. cancel may race
 * request, but never closes descriptors; stop is called only AFTER join.
 * Cancellation is sticky until a quiescent start, checked at most every 50ms.
 * No inference/model policy is implemented here. Initialize with {.fd=-1}. */
struct pw_client {
 int fd;
 pid_t pid;
 size_t input_bytes,output_count,output_bytes[32];
 unsigned timeout_ms;
 uint64_t next_id;
 atomic_bool cancelled;
};
int pw_start(struct pw_client *,const char *const[],size_t,size_t,const size_t *,unsigned);
int pw_request(struct pw_client *,uint64_t,const float *,size_t,float *const[],const size_t[]);
void pw_cancel(struct pw_client *);
int pw_priority(const struct pw_client *,int);
/* Non-blocking liveness check, same requester thread as pw_request. Returns 0
 * while the worker runs, 1 once it has exited (reaped; the socket is shut down
 * so a later request fails fast) or was never started. pw_stop stays required. */
int pw_exited(struct pw_client *);
int pw_stop(struct pw_client *);
#endif
