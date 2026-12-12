/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: qi.xu@artinchip.com
 *  Desc: mpp frame allocator - unified alloc/free interface with refcount
 */

#ifndef MPP_FRAME_ALLOCATOR_H
#define MPP_FRAME_ALLOCATOR_H

#ifdef __cplusplus
extern "C" {
#endif

#include "mpp_dec_type.h"
#include "dma_allocator.h"

/**
 * mpp_frame_alloc - alloc a frame buffer
 * @frame: output, filled with buffer info on success
 * @width: image width
 * @height: image height
 * @format: pixel format (enum mpp_pixel_format)
 *
 * On success return 0, refcount = 1 held by the caller.
 * Fields guaranteed valid (portable interface, see design doc 5.3):
 * buf.phy_addr[3], buf.stride[3], buf.size, buf.format.
 */
int mpp_frame_alloc(struct mpp_frame *frame, int width, int height,
		    enum mpp_pixel_format format);

/**
 * mpp_frame_free - release one reference
 * @frame: frame obtained via mpp_frame_alloc / mpp_frame_ref / mpp_frame_import
 *
 * Does refcount - 1; when it reaches 0: delete the table entry ->
 * register tombstone -> call backend to free the underlying buffer.
 * If the frame is not in the table (not registered, already freed),
 * logw is printed (tombstone detection).
 */
void mpp_frame_free(struct mpp_frame *frame);

/**
 * mpp_frame_ref - add one reference
 * @frame: frame already registered in the table
 *
 * Call explicitly before sharing the frame to a new holder, refcount + 1.
 * Return 0 on success; negative value if not found (use-after-free suspect).
 */
int mpp_frame_ref(struct mpp_frame *frame);

/**
 * mpp_frame_import - register an externally constructed frame into the table
 * @frame: external frame (e.g. vin vb, caller filled phy_addr),
 *         buf.phy_addr must be valid
 * @release_cb: callback when refcount reaches 0 (responsible for returning
 *              the external memory), can be NULL (NULL means the layer only
 *              deletes the table entry, caller manages the memory itself)
 *
 * If phy_addr conflicts with an existing entry (double import),
 * negative value is returned.
 */
int mpp_frame_import(struct mpp_frame *frame,
		     void (*release_cb)(struct mpp_frame *frame));

/**
 * mpp_frame_sync - cache coherency operation on frame data
 * @frame: target frame
 * @flag: CACHE_CLEAN (CPU wrote, hand over to hardware) /
 *        CACHE_INVALID (hardware wrote, CPU is going to read) /
 *        CACHE_FLUSH (clean then invalid)
 *
 * Reuses enum dma_buf_sync_flag (see dma_allocator.h).
 * luban implementation calls dmabuf_sync (ioctl);
 * luban-lite implementation calls aicos cache interface.
 */
int mpp_frame_sync(struct mpp_frame *frame, enum dma_buf_sync_flag flag);

/*
 * Debug build: MPP_FRAME_DEBUG enables call site tracking (file:line)
 * for alloc/ref/free, and leak report at process exit.
 * The macro variants keep the API name unchanged for callers, so no
 * caller code change is needed. The public symbols (mpp_frame_alloc /
 * free / ref) still exist in the library, prebuilt callers keep linking.
 */
#ifdef MPP_FRAME_DEBUG
int mpp_frame_alloc_dbg(struct mpp_frame *frame, int width, int height,
			enum mpp_pixel_format format, const char *file, int line);
int mpp_frame_ref_dbg(struct mpp_frame *frame, const char *file, int line);
void mpp_frame_free_dbg(struct mpp_frame *frame, const char *file, int line);

#define mpp_frame_alloc(f, w, h, fmt) \
	mpp_frame_alloc_dbg((f), (w), (h), (fmt), __FILE__, __LINE__)
#define mpp_frame_ref(f) \
	mpp_frame_ref_dbg((f), __FILE__, __LINE__)
#define mpp_frame_free(f) \
	mpp_frame_free_dbg((f), __FILE__, __LINE__)
#endif

#ifdef __cplusplus
}
#endif

#endif /* MPP_FRAME_ALLOCATOR_H */
