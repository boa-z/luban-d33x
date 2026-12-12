/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _MPP_DISP_H_
#define _MPP_DISP_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <video/mpp_types.h>
#include <stdint.h>

/**
 * THREADING MODEL
 *
 * This API is designed for a three-phase usage pattern:
 *
 *   Phase 1 — Initialization (single-threaded):
 *     mpp_disp_device_create()
 *     mpp_disp_output_create()
 *     mpp_disp_layer_create()
 *
 *   Phase 2 — Frame loop (single writer, safe concurrent commit):
 *     mpp_disp_layer_configure() / set_property()   [writer thread only]
 *     mpp_disp_commit[_async[_cb]]()                [any thread, mutex-protected]
 *
 *   Phase 3 — Cleanup (single-threaded, no in-flight commits):
 *     mpp_disp_layer_destroy()
 *     mpp_disp_output_destroy()
 *     mpp_disp_device_destroy()
 *
 * Thread safety by API group:
 *
 *   Commit APIs (commit, commit_async, commit_async_cb, eventfd_wait):
 *     Thread-safe.  Protected by internal per-output slots.
 *     At most one commit may be in-flight per output at any time;
 *     different outputs may be committed concurrently.
 *
 *   Configuration APIs (configure, set_property, unset_property):
 *     NOT thread-safe.  These modify the layer's pending state without
 *     locking.  Must be called from a single writer thread, and must
 *     complete before the next commit that includes this layer.
 *
 *   Lifecycle APIs (create/destroy for device, output, layer):
 *     NOT thread-safe.  Must be called when no other threads are
 *     concurrently accessing the parent object or any of its children.
 *     In particular, device_destroy() must be called after all in-flight
 *     async commits have completed (the implementation waits internally,
 *     but the caller should not rely on this as a synchronization point).
 *
 * Callback restriction:
 *   The completion callback (mpp_disp_commit_async_cb) runs on an internal
 *   thread.  Do NOT call any commit API from within the callback — it
 *   will either deadlock (same mutex) or return -EBUSY.
 *
 * Rationale:
 *   Configuration is lock-free by design.  A typical display loop writes
 *   pending state from a single thread, then issues one commit per frame.
 *   Adding per-layer locks would penalize multi-property configuration
 *   without improving correctness for the intended usage pattern.
 */

/**
 * Forward declarations
 */
struct mpp_disp_device;
struct mpp_disp_output;
struct mpp_disp_layer;

/**
 * Device management
 */
struct mpp_disp_device *mpp_disp_device_create(const char *drm_node);
void mpp_disp_device_destroy(struct mpp_disp_device *dev);

#define MPP_DISP_FIRST_CRTC    (-1)

/**
 * mpp_disp_device_get_crtc_id - Get a CRTC id allowed by a possible_crtcs mask
 * @dev: Device object
 * @possible_crtcs: DRM CRTC bitmask; bit N refers to CRTC index N, the same
 *                  encoding as drmModePlane.possible_crtcs.  Passing
 *                  MPP_DISP_FIRST_CRTC selects the first CRTC.
 * @id: [out] CRTC id, pass it to mpp_disp_output_create()
 *
 * The first CRTC whose index bit is set in @possible_crtcs is returned.
 *
 * Return: 0 on success, -EINVAL on bad arguments, -ENOENT if no CRTC of
 *         this device matches @possible_crtcs.
 */
int mpp_disp_device_get_crtc_id(struct mpp_disp_device *dev,
				uint32_t possible_crtcs, uint32_t *id);

/**
 * Output management
 */

/**
 * mpp_disp_output_create - Create an output object for a CRTC
 * @dev: Device object
 * @crtc_id: CRTC ID, or MPP_DISP_FIRST_CRTC to use the first available CRTC
 *
 * For single-display scenarios, pass MPP_DISP_FIRST_CRTC to automatically
 * select the first CRTC.
 *
 * Return: Pointer to output object on success, NULL on failure.
 */
struct mpp_disp_output *mpp_disp_output_create(struct mpp_disp_device *dev,
					    uint32_t crtc_id);
void mpp_disp_output_destroy(struct mpp_disp_output *output);

/**
 * mpp_disp_output_get_screen_size - Get the resolution of this output's screen
 * @output: Output object
 * @size:   [out] Screen width and height in pixels
 *
 * The size is captured when the device is created, from the CRTC's active
 * mode or, if it has none, from the preferred mode of the connected connector
 * bound to it.
 *
 * Return: 0 on success; -EINVAL on bad arguments; -ENODATA when the mode
 *         could not be determined (@size is then zeroed).
 */
int mpp_disp_output_get_screen_size(struct mpp_disp_output *output,
				    struct mpp_size *size);

/**
 * Layer management
 */
struct mpp_disp_layer *mpp_disp_layer_create(struct mpp_disp_output *output);
void mpp_disp_layer_destroy(struct mpp_disp_layer *layer);

/**
 * enum mpp_disp_layer_prop - Layer property identifiers
 *
 * Used with mpp_disp_layer_set_property() / mpp_disp_layer_unset_property()
 * for O(1) property lookup.
 */
enum mpp_disp_layer_prop {
	MPP_DISP_PROP_CRTC_X = 0,
	MPP_DISP_PROP_CRTC_Y,
	MPP_DISP_PROP_CRTC_W,
	MPP_DISP_PROP_CRTC_H,
	MPP_DISP_PROP_SRC_X,
	MPP_DISP_PROP_SRC_Y,
	MPP_DISP_PROP_SRC_W,
	MPP_DISP_PROP_SRC_H,
	MPP_DISP_PROP_ZPOS,
	MPP_DISP_PROP_BLEND_MODE,
	/* Value is a hardware group (DE layer) id; unset clears the pin. */
	MPP_DISP_PROP_HW_LAYER_ID,
	MPP_DISP_PROP_MPP_BUF,

	MPP_DISP_PROP_COUNT,
};

/**
 * Property setting (core interface)
 */
int mpp_disp_layer_set_property(struct mpp_disp_layer *layer,
			       enum mpp_disp_layer_prop prop, uint64_t value);
int mpp_disp_layer_unset_property(struct mpp_disp_layer *layer,
				 enum mpp_disp_layer_prop prop);

/**
 * mpp_disp_commit - Synchronous atomic commit for a single output
 * @output: Output to commit
 * @flags:  DRM atomic commit flags.  DRM_MODE_ATOMIC_TEST_ONLY validates
 *          the plan without applying it (supported in both DIRECT and IPC
 *          mode); on success the layer state stays pending.
 *
 * Blocks until the DRM atomic commit completes.  All layers belonging
 * to @output are included in a single atomic request.
 *
 * Return: 0 on success, negative errno on failure.
 *   -EBUSY: This output already has a commit (sync or async) in-flight.
 *           Other outputs may still be committed concurrently.
 */
int mpp_disp_commit(struct mpp_disp_output *output, uint32_t flags);

/**
 * mpp_disp_commit_cb_fn - Asynchronous commit completion callback
 * @dev:       Device that completed the commit
 * @result:    0 on success, negative errno on failure
 * @user_data: Opaque pointer passed to mpp_disp_commit_async_cb()
 *
 * Invoked from an internal completion thread when the async commit finishes.
 * Keep callback short — it blocks the completion thread.
 */
typedef void (*mpp_disp_commit_cb_fn)(struct mpp_disp_device *dev,
				     int result, void *user_data);

/**
 * mpp_disp_commit_async - Asynchronous atomic commit (eventfd mode)
 * @output:   Output to commit
 * @flags:    Commit flags (reserved for DRM atomic commit flags)
 * @event_fd: [out] eventfd descriptor for completion notification
 *
 * Queues an atomic commit and returns immediately.  The commit is
 * completed when the hardware flips at the next VSYNC (Direct mode)
 * or when the server finishes the commit (IPC mode).
 *
 * The caller can:
 *   - Poll/select/epoll on @event_fd for readability
 *   - Call mpp_disp_eventfd_wait() to block until completion
 *   - Call mpp_disp_eventfd_status() to check completion without blocking
 *
 * IMPORTANT: The caller MUST close @event_fd after use (via close()
 * or mpp_disp_eventfd_wait which auto-closes).
 *
 * Direct mode lazily creates an internal completion thread on first call.
 * This thread consumes DRM page-flip events via drmHandleEvent() and
 * signals @event_fd on completion.  Thread creation can fail and will
 * propagate the error to the caller.  IPC mode does not create a thread
 * (the server signals @event_fd directly via SCM_RIGHTS).
 *
 * Constraints:
 *   - At most 1 commit may be in-flight per output.
 *     A second call on the same output before the first completes
 *     returns -EBUSY.  Different outputs can be in flight concurrently.
 *   - mpp_disp_commit_async() and mpp_disp_commit_async_cb() share
 *     the output's in-flight slot and are mutually exclusive.
 *
 * THREAD SAFETY:
 *   Safe to call from any thread.  Protected by internal mutex.
 *
 * Return: 0 on success (event_fd is valid), negative errno on failure.
 *   -EBUSY: This output already has a commit in-flight.
 *   -EINVAL: Invalid parameters.
 *   -ENOMEM: Failed to allocate eventfd.
 *   -EAGAIN (or other negative errno): Internal thread creation failed.
 */
int mpp_disp_commit_async(struct mpp_disp_output *output,
			  uint32_t flags, int *event_fd);

/**
 * mpp_disp_commit_async_cb - Asynchronous commit with callback
 * @output:    Output to commit
 * @flags:     Commit flags
 * @cb:        Callback function, invoked when commit completes
 * @user_data: Opaque pointer passed to callback
 *
 * Same as mpp_disp_commit_async but instead of returning a event_fd,
 * registers a callback that will be invoked from an internal
 * completion thread when the commit finishes.
 *
 * Constraints:
 *   - Same as mpp_disp_commit_async (1 in-flight per output).
 *   - Mutually exclusive with mpp_disp_commit_async() — both share
 *     the output's in-flight slot.  Returns -EBUSY if either is pending.
 *   - @result is the commit result: 0 on success, negative errno when
 *     the server rejected the commit or the completion is inconsistent.
 *   - Callback runs in an internal completion thread (lazily created
 *     on first call).  Keep callback short — it blocks the thread.
 *   - Do NOT call commit/commit_async/commit_async_cb from within
 *     the callback — it will deadlock or return -EBUSY.
 *
 * THREAD SAFETY:
 *   Safe to call from any thread.  Protected by internal mutex.
 *
 * Return: 0 on success, negative errno on failure.
 *   -EBUSY: A previous async commit (eventfd or callback) is pending.
 */
int mpp_disp_commit_async_cb(struct mpp_disp_output *output,
			    uint32_t flags,
			    mpp_disp_commit_cb_fn cb, void *user_data);

/**
 * mpp_disp_eventfd_wait - Block until an async commit eventfd signals
 * @dev:        Device that initiated the async commit
 * @event_fd:   Fence fd returned by mpp_disp_commit_async()
 * @timeout_ms: Timeout in milliseconds (-1 for infinite)
 *
 * Blocks until the eventfd signals (commit completed) or timeout.
 * On completion, returns the commit result and automatically closes
 * @event_fd and releases the output's in-flight slot.
 *
 * On timeout, -ETIMEDOUT is returned WITHOUT closing @event_fd or
 * releasing the slot: the commit may still complete later.  The caller
 * may call this function again with the same @event_fd and a longer
 * timeout.  Until the commit completes, further commits on that output
 * return -EBUSY.
 *
 * Return: 0 on success (commit OK), negative errno on failure/timeout.
 *   -ETIMEDOUT: Timeout expired; @event_fd and the in-flight slot are kept.
 *   -EPROTO: Completion result is inconsistent (missing/stale ack).
 */
int mpp_disp_eventfd_wait(struct mpp_disp_device *dev, int event_fd,
		       int timeout_ms);

/**
 * mpp_disp_eventfd_status - Non-blocking eventfd status query
 * @event_fd: Fence fd returned by mpp_disp_commit_async()
 *
 * Return:
 *   1: Completed successfully.
 *   0: Still pending.
 *   <0: Error (negative errno).
 *
 * Does NOT close the event_fd.
 */
int mpp_disp_eventfd_status(int event_fd);

/**
 * enum mpp_disp_blend_mode - Blend mode for layer compositing
 *
 * Values mirror the kernel's DRM_MODE_BLEND_* (include/drm/drm_blend.h).
 * That header is kernel-internal and not exported to userspace, so the
 * values are spelled out here rather than inherited.
 *
 * @MPP_DISP_BLEND_PREMULTI: RGB already holds the alpha multiply
 * @MPP_DISP_BLEND_COVERAGE: Straight alpha; the display engine applies the multiply
 * @MPP_DISP_BLEND_PIXEL_NONE: Pixel alpha is ignored (not registered by the driver)
 */
enum mpp_disp_blend_mode {
	MPP_DISP_BLEND_PREMULTI   = 0,
	MPP_DISP_BLEND_COVERAGE   = 1,
	MPP_DISP_BLEND_PIXEL_NONE = 2,
};

/**
 * enum mpp_disp_layer_config_flag - Layer configuration flags
 * @MPP_DISP_CONFIG_PIN_HW_LAYER:
 *     Pin this layer to the hardware group selected by @hw_layer_id.
 *     If the target group does not exist or cannot accept the layer,
 *     the whole CRTC commit fails.
 */
enum mpp_disp_layer_config_flag {
	MPP_DISP_CONFIG_PIN_HW_LAYER = (1 << 0),
};


/**
 * struct mpp_disp_layer_config - Layer configuration structure
 * @buf: Pointer to MPP buffer
 * @dst: Destination rectangle on CRTC
 * @src: Source crop rectangle in buffer
 * @zpos: Z-order position
 * @flags: Bitmask of mpp_disp_layer_config_flag
 * @alpha: Alpha blending configuration
 * @blend_mode: Blend mode for compositing (see enum mpp_disp_blend_mode)
 * @hw_layer_id: Hardware group (DE layer) to pin to when
 *     MPP_DISP_CONFIG_PIN_HW_LAYER is set in @flags.  Ignored otherwise.
 *
 * Usage example:
 *     struct mpp_disp_layer_config config = {0};
 *     config.buf = &my_buf;
 *     config.dst = (struct mpp_rect){0, 0, 1024, 600};
 *     config.src = (struct mpp_rect){0, 0, 1024, 600};
 *     mpp_disp_layer_configure(layer, &config);
 */
struct mpp_disp_layer_config {
	struct mpp_buf *buf;
	struct mpp_rect dst;
	struct mpp_rect src;
	uint32_t zpos;
	uint32_t flags;
	struct {
		uint8_t enable;
		uint8_t mode;
		uint16_t value;
	} alpha;
	uint8_t blend_mode;
	uint32_t hw_layer_id;
};

/**
 * Convenience functions
 * Quickly configure all common properties of a layer
 */
int mpp_disp_layer_configure(struct mpp_disp_layer *layer,
			   const struct mpp_disp_layer_config *config);

/**
 * mpp_disp_layer_add_mpp_buf - Pre-import a mpp_buf into the fb cache
 * @layer: Layer to bind buffer to
 * @buf:   Buffer descriptor with fd[] populated
 *
 * Adds @buf to the framebuffer cache without making it the active buffer.
 * In IPC mode, sends an asynchronous MSG_MPP_BUF_ADD to the server to
 * pre-create DRM framebuffer resources.  In DIRECT mode, calls
 * util_fb_cache_acquire() on the device-global fb_list.
 *
 * Idempotent: re-adding the same fd (same width/height/format) is a no-op.
 * The buffer becomes the layer's active buffer only when subsequently
 * selected via mpp_disp_layer_set_property(MPP_DISP_PROP_MPP_BUF).
 *
 * Return: 0 on success, -EAGAIN if ring buffer full, negative errno on failure.
 */
int mpp_disp_layer_add_mpp_buf(struct mpp_disp_layer *layer,
			      struct mpp_buf *buf);

/**
 * mpp_disp_layer_remove_mpp_buf - Evict a mpp_buf from the fb cache
 * @layer: Layer the buffer was bound to
 * @buf:   Buffer descriptor with fd[0] populated for identification
 *
 * Removes @buf from the framebuffer cache and releases associated DRM
 * resources (GEM handles + DRM framebuffer).  In IPC mode, sends an
 * asynchronous MSG_MPP_BUF_REMOVE to the server.
 *
 * Returns -EBUSY if @buf is currently the layer's active buffer
 * (i.e., was set via MPP_DISP_PROP_MPP_BUF and has not been replaced).
 *
 * Return: 0 on success, -EBUSY if active, -ENOENT if not found.
 */
int mpp_disp_layer_remove_mpp_buf(struct mpp_disp_layer *layer,
				 struct mpp_buf *buf);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* _MPP_DISP_H_ */
