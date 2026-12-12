// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef NV16_LATEST_H
#define NV16_LATEST_H
#include <stddef.h>
#include <stdint.h>
/* Zero-init before open. Caller serializes all operations. Tight NV16 only:
 * two width*height planes, even width. put copies borrowed planes before return.
 * Single pending slot, latest replaces pending; take swaps ownership without
 * copying. Read frame after each successful take (address may alternate).
 * Frame is valid until next take/close, unaffected by put. No thread or backend.
 * Close only after consumer has returned; discard does not invalidate frame. */
struct nv16_latest {
 size_t plane_bytes;
 unsigned char *slot,*frame;
 int pending;
 uint32_t seq;
 uint64_t stamp,overwritten;
};
int nv16_latest_open(struct nv16_latest *,int,int);
void nv16_latest_close(struct nv16_latest *);
int nv16_latest_put(struct nv16_latest *,const void *,size_t,const void *,size_t,uint32_t,uint64_t);
int nv16_latest_take(struct nv16_latest *,uint32_t *,uint64_t *);
void nv16_latest_discard(struct nv16_latest *);
#endif
