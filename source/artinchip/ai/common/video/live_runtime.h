// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef LIVE_RUNTIME_H
#define LIVE_RUNTIME_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include "nv16_latest.h"
/* Start/stop must not be called from callbacks or signal context. Object and
 * synchronization primitives have process lifetime; never memset/destroy them.
 * Backend open may partially fail: close MUST tolerate partial initialization.
 * open and the inference thread inherit SIGINT blocked, so foreground-group
 * Ctrl+C is handled by the application rather than killing fork/exec workers.
 * The start caller's complete mask is restored on success and rollback. Other
 * signals are unchanged; callers must leave SIGTERM usable for worker stop.
 * infer borrows immutable owned NV16 until return; result is value-copied.
 * cancel must wake infer with a bounded deadline; close owns final child reap.
 * START is externally serialized with lifecycle calls; STOP is concurrent-safe.
 * enter/leave admits a single camera callback including DMA/overlay; stop drains
 * it before backend close. No borrowed camera pointer survives submit return.
 * Plane layout here is tightly packed NV16 (two w*h planes); caller establishes
 * pitch from capture configuration: video_plane has length but no stride field.
 * Sequence is caller loop sequence, timestamp monotonic acquisition time.
 */
struct live_backend {
 int (*open)(void *);
 int (*infer)(void *,const unsigned char *,uint32_t,uint64_t,void *);
 void (*cancel)(void *);
 void (*close)(void *);
 void *context;
};
struct live_runtime {
 pthread_mutex_t lock;
 pthread_cond_t cond;
 int state,failed,callback;
 pthread_t thread;
 size_t result_bytes;
 struct nv16_latest frames;
 void *result,*working;
 uint64_t interval,cycles;
 struct live_backend backend;
};
#define LIVE_RUNTIME_INITIALIZER {.lock=PTHREAD_MUTEX_INITIALIZER,.cond=PTHREAD_COND_INITIALIZER}
int live_start(struct live_runtime *,int,int,size_t,uint64_t,const struct live_backend *);
int live_enter(struct live_runtime *);
void live_leave(struct live_runtime *);
/* Sticky adapter/DMA error; discard pending input and old result before leave.
 * Not signal-safe. Admitted submissions commit only when callback leaves. */
void live_report_error(struct live_runtime *);
/* returns 1 copied, 0 throttled/contended, -1 stopped/failed/invalid */
int live_submit(struct live_runtime *,const void *,size_t,const void *,size_t,uint32_t,uint64_t);
int live_snapshot(struct live_runtime *,void *);
/* snapshot: 0 copied, 1 contended (out unchanged), -1 sticky failure.
 * Consumer result and payload stamp remain a single copy; no new stamp is
 * synthesized on repeated reads. Adapter retains its original 5-second TTL. */
int live_failed(struct live_runtime *);
void live_stop(struct live_runtime *);
#endif
