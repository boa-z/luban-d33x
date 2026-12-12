// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef AI_VIDEO_FRAME_IO_H
#define AI_VIDEO_FRAME_IO_H
#include <stddef.h>
#include <stdint.h>
/* Synchronous, single-owner, no locks, allocations, DMA sync or scheduler.
 * Caller borrows CPU-accessible planes for the duration of each call. NV16 only:
 * even width, Y then interleaved UV, height rows each. File has no header/padding.
 * init before open; close is idempotent, consumes fd even on close error (no retry).
 * NULL paths disable I/O. Open source before sinks; keep it open for protection.
 * Files must be regular, exclusively owned by caller (no concurrent mutation).
 * Failure can leave partial destination bytes/modified planes: discard on error. */
struct vt_plane { void *data; size_t stride, capacity; };
struct vt_nv16 { size_t width, height; struct vt_plane plane[2]; };
struct vt_replay { uint64_t source_frame, loop_epoch; int valid; };
struct vt_source { int fd, loop, failed; size_t width, height; uint64_t frames, next, epoch; };
struct vt_sink { int fd, failed; };
#define VT_SOURCE_INIT { .fd = -1 }
#define VT_SINK_INIT { .fd = -1 }
/* All indices are application indices, NOT driver sequence. Stamp/age are ns
 * in CLOCK_MONOTONIC domain only; independent valid bits avoid invented identity.
 * Result may belong to an earlier frame. Payload and trigger remain private. */
struct vt_metadata {
 uint64_t display_capture_index, result_source_index, source_stamp_ns, age_ns;
 int display_valid, result_valid, stamp_valid, age_valid;
 struct vt_replay replay;
};
int vt_nv16_validate(const struct vt_nv16 *frame);
int vt_source_open(struct vt_source *, const char *path, size_t width, size_t height, int loop);
/* 1 frame, 0 EOF/disabled, -1 error; EOF loops only at complete frame boundary. */
int vt_source_read(struct vt_source *, const struct vt_nv16 *, struct vt_replay *);
int vt_source_close(struct vt_source *);
/* fstat inode/device comparison BEFORE ftruncate; follows symlinks safely.
 * protected_source may be NULL. No arbitrary fd ownership transfer. */
int vt_sink_open(struct vt_sink *, const char *path, const struct vt_source *protected_source);
/* Additionally protect an already-open output (e.g. raw against metadata). */
int vt_sink_open_guarded(struct vt_sink *, const char *path,
                         const struct vt_source *, const struct vt_sink *peer);
int vt_sink_write(struct vt_sink *, const struct vt_nv16 *);
int vt_sink_metadata(struct vt_sink *, const struct vt_metadata *);
int vt_sink_close(struct vt_sink *);
/* Write one raw frame; raw+metadata are NOT an atomic pair. Caller must mark
 * evidence invalid unless BOTH writes AND closes succeed. No fflush: fd I/O. */
#endif
