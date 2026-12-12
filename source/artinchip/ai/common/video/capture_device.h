// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef CAPTURE_DEVICE_H
#define CAPTURE_DEVICE_H
#include <stddef.h>
#include <time.h>
#include <linux/videodev2.h>
#define CAPTURE_DEVICE_BUFFERS 8
struct capture_mapping { void *address; size_t length; int fd; };
/* Exclusive fd/mapping owner. Init once; calls externally serialized.
 * format is G_FMT readback, never the requested geometry. Views are borrowed
 * until release/close: caller must first drain consumers and disable scanout.
 * MMAP queue, multi-planar capture only; no media-topology discovery. */
struct capture_device {
 int fd, allocated, streaming;
 unsigned count;
 struct v4l2_format format;
 struct capture_mapping buffers[CAPTURE_DEVICE_BUFFERS][VIDEO_MAX_PLANES];
};
void capture_device_init(struct capture_device *d);
int capture_device_open(struct capture_device *d,const char *path);
int capture_device_configure(struct capture_device *d,unsigned w,unsigned h,unsigned fmt,unsigned planes);
int capture_device_compact_nv16(const struct v4l2_format *f);
int capture_device_allocate(struct capture_device *d,unsigned count);
int capture_device_start(struct capture_device *d);
int capture_device_stop(struct capture_device *d);
int capture_device_release(struct capture_device *d);
int capture_device_close(struct capture_device *d);
#endif
