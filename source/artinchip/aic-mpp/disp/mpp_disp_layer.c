/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <video/mpp_types.h>

#include <sys/stat.h>
#include "mpp_disp.h"
#include "mpp_disp_internal.h"
#include "mpp_disp_layer.h"
#include "ipc/mpp_disp_protocol.h"
#include "ipc/mpp_disp_transport.h"
#include "util/format.h"
#include "util/buffer.h"

/*
 * _set_active_buffer - Set the active buffer for a layer
 * @layer: Layer to modify
 * @buf:   Buffer descriptor with fd[] populated
 *
 * IPC mode: copies @buf directly, sets fb_changed.
 * Direct mode: looks up fb_cache by fd[0]; on miss imports and creates
 * a DRM framebuffer via util_fb_cache_acquire().
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _set_active_buffer(struct mpp_disp_layer *layer,
			      struct mpp_buf *buf)
{
	struct mpp_disp_device *dev;
	struct util_fb_cache_entry *old_entry, *new_entry;

	if (!layer || !buf)
		return -EINVAL;

	dev = layer->output->device;

	if (dev->commit_mode == MPP_DISP_COMMIT_IPC) {
		layer->ipc_buf = *buf;
		layer->fb_changed = true;
		return 0;
	}

	old_entry = layer->fb_entry;
	if (old_entry) {
		const struct util_format_info *finfo = util_format_lookup_mpp(buf->format);
		int num_planes = finfo ? finfo->planes : 1;

		if (!memcmp(old_entry->buf.fd, buf->fd, num_planes * sizeof(int))) {
			layer->fb_id      = old_entry->fb_id;
			layer->gem_handle = old_entry->gem_handle;
			return 0;
		}
	}

	new_entry = util_fb_cache_acquire(dev->drm_fd, &dev->fb_list, buf);
	if (!new_entry) {
		if (old_entry) {
			layer->fb_entry   = old_entry;
			layer->fb_id      = old_entry->fb_id;
			layer->gem_handle = old_entry->gem_handle;
		}
		return -EINVAL;
	}

	layer->fb_entry    = new_entry;
	layer->fb_id       = new_entry->fb_id;
	layer->gem_handle  = new_entry->gem_handle;
	layer->fb_changed = true;
	return 0;
}

int mpp_disp_layer_add_mpp_buf(struct mpp_disp_layer *layer,
			      struct mpp_buf *buf)
{
	struct mpp_disp_device *dev;

	if (!layer || !buf)
		return -EINVAL;

	dev = layer->output->device;

	if (dev->commit_mode == MPP_DISP_COMMIT_IPC) {
		uint32_t wr = dev->shm_header->buf_req_wr;
		uint32_t rd = dev->shm_header->buf_req_rd;
		if (wr - rd >= MPP_DISP_MAX_BUF_REQS)
			return -EAGAIN;

		uint32_t slot = wr % MPP_DISP_MAX_BUF_REQS;
		const struct util_format_info *finfo = util_format_lookup_mpp(buf->format);
		if (!finfo)
			return -EINVAL;
		int num_planes = finfo->planes;

		dev->shm_header->buf_reqs[slot].width      = buf->size.width;
		dev->shm_header->buf_reqs[slot].height     = buf->size.height;
		dev->shm_header->buf_reqs[slot].format     = util_format_to_drm_fourcc(buf->format);
		dev->shm_header->buf_reqs[slot].num_planes = num_planes;
		for (int p = 0; p < num_planes; p++)
			dev->shm_header->buf_reqs[slot].stride[p] = buf->stride[p];
		for (int p = num_planes; p < 4; p++)
			dev->shm_header->buf_reqs[slot].stride[p] = 0;
		dev->shm_header->buf_req_wr = wr + 1;

		struct mpp_disp_msg_header header = {
			.magic        = MPP_DISP_MSG_MAGIC,
			.type         = MPP_DISP_MSG_MPP_BUF_ADD,
			.seq_num      = __atomic_add_fetch(&dev->seq_num, 1, __ATOMIC_RELAXED),
			.payload_size = 0,
		};
		return mpp_disp_transport_send(dev->ipc_sock, &header,
					      NULL, 0,
					      buf->fd, num_planes);
	}

	/* DIRECT mode: acquire cache entry without setting active buffer */
	if (!util_fb_cache_acquire(dev->drm_fd, &dev->fb_list, buf))
		return -EINVAL;

	return 0;
}

int mpp_disp_layer_remove_mpp_buf(struct mpp_disp_layer *layer,
				 struct mpp_buf *buf)
{
	struct mpp_disp_device *dev;

	if (!layer || !buf)
		return -EINVAL;

	dev = layer->output->device;

	if (dev->commit_mode == MPP_DISP_COMMIT_IPC) {
		if (layer->ipc_buf.fd[0] == buf->fd[0])
			return -EBUSY;

		uint32_t wr = dev->shm_header->buf_req_wr;
		uint32_t rd = dev->shm_header->buf_req_rd;
		if (wr - rd >= MPP_DISP_MAX_BUF_REQS)
			return -EAGAIN;

		uint32_t slot = wr % MPP_DISP_MAX_BUF_REQS;
		dev->shm_header->buf_reqs[slot].width  = buf->size.width;
		dev->shm_header->buf_reqs[slot].height = buf->size.height;
		dev->shm_header->buf_reqs[slot].format = util_format_to_drm_fourcc(buf->format);
		dev->shm_header->buf_req_wr = wr + 1;

		struct mpp_disp_msg_header header = {
			.magic        = MPP_DISP_MSG_MAGIC,
			.type         = MPP_DISP_MSG_MPP_BUF_REMOVE,
			.seq_num      = __atomic_add_fetch(&dev->seq_num, 1, __ATOMIC_RELAXED),
			.payload_size = 0,
		};
		return mpp_disp_transport_send(dev->ipc_sock, &header,
					      NULL, 0,
					      &buf->fd[0], 1);
	}

	/* DIRECT mode */
	if (layer->fb_entry && layer->fb_entry->buf.fd[0] == buf->fd[0])
		return -EBUSY;

	return util_fb_cache_release(dev->drm_fd, &dev->fb_list, buf);
}

/*
 * mpp_disp_layer_clear_fb - Clear all framebuffer references in a layer
 * @layer: Layer whose fb references to clear
 *
 * Zeroes fb_entry, fb_id, gem_handle, and ipc_buf.
 * Does NOT release DRM resources — only disassociates the layer
 * from the cached entries.  Idempotent.
 */
static void mpp_disp_layer_clear_fb(struct mpp_disp_layer *layer)
{
	if (!layer)
		return;

	layer->fb_entry      = NULL;
	layer->fb_id         = 0;
	layer->gem_handle    = 0;
	layer->ipc_buf       = (struct mpp_buf){ .fd = { [0 ... 2] = -1 } };
}

/**
 * mpp_disp_layer_create - Create a new layer on an output
 * @output: Output to attach the layer to
 *
 * Allocates and initialises a layer with default zpos (auto-increment)
 * and appends it to the output's layer array.
 *
 * Return: layer pointer on success, NULL on failure.
 */
struct mpp_disp_layer *mpp_disp_layer_create(struct mpp_disp_output *output)
{
	struct mpp_disp_layer *layer;

	if (!output) {
		DISP_ERR("Invalid output\n");
		return NULL;
	}

	layer = calloc(1, sizeof(*layer));
	if (!layer) {
		DISP_ERR("Failed to allocate layer structure\n");
		return NULL;
	}

	layer->output            = output;
	layer->pending.zpos      = output->num_layers;
	layer->pending.flags     = 0;
	layer->assigned_plane_id = 0;
	layer->fb_entry          = NULL;
	layer->ipc_buf           = (struct mpp_buf){ .fd = { [0 ... 2] = -1 } };
	layer->fb_changed        = false;

	if (output->num_layers >= output->max_layers) {
		free(layer);
		return NULL;
	}

	output->layers[output->num_layers++] = layer;

	DISP_INFO("Layer created: zpos=%d, output layers=%d\n",
	       layer->pending.zpos, output->num_layers);
	return layer;
}

/**
 * mpp_disp_layer_destroy - Destroy a layer and remove it from its output
 * @layer: Layer to destroy
 *
 * Releases framebuffer references, removes the layer from the output's
 * array (compacting it), and frees the layer memory.
 *
 * Safe to call with NULL (no-op).
 */
void mpp_disp_layer_destroy(struct mpp_disp_layer *layer)
{
	int i;

	if (!layer)
		return;

	DISP_INFO("Layer destroyed: zpos=%d\n", layer->pending.zpos);

	mpp_disp_layer_clear_fb(layer);

	for (i = 0; i < layer->output->num_layers; i++) {
		if (layer->output->layers[i] == layer) {
			for (int j = i; j < layer->output->num_layers - 1; j++)
				layer->output->layers[j] =
					layer->output->layers[j + 1];
			layer->output->num_layers--;
			layer->output->layers[layer->output->num_layers] = NULL;
			break;
		}
	}

	free(layer);
}

struct layer_prop_handler {
	const char *name;
	size_t offset;
	bool is_signed;
	int  shift;
};

static const struct layer_prop_handler _prop_handlers[MPP_DISP_PROP_COUNT] = {
	[MPP_DISP_PROP_CRTC_X]     = { "CRTC_X",     offsetof(struct mpp_disp_layer_state, crtc_x),     true,  0 },
	[MPP_DISP_PROP_CRTC_Y]     = { "CRTC_Y",     offsetof(struct mpp_disp_layer_state, crtc_y),     true,  0 },
	[MPP_DISP_PROP_CRTC_W]     = { "CRTC_W",     offsetof(struct mpp_disp_layer_state, crtc_w),     false, 0 },
	[MPP_DISP_PROP_CRTC_H]     = { "CRTC_H",     offsetof(struct mpp_disp_layer_state, crtc_h),     false, 0 },
	[MPP_DISP_PROP_SRC_X]      = { "SRC_X",      offsetof(struct mpp_disp_layer_state, src_x),      false, 16 },
	[MPP_DISP_PROP_SRC_Y]      = { "SRC_Y",      offsetof(struct mpp_disp_layer_state, src_y),      false, 16 },
	[MPP_DISP_PROP_SRC_W]      = { "SRC_W",      offsetof(struct mpp_disp_layer_state, src_w),      false, 16 },
	[MPP_DISP_PROP_SRC_H]      = { "SRC_H",      offsetof(struct mpp_disp_layer_state, src_h),      false, 16 },
	[MPP_DISP_PROP_ZPOS]       = { "zpos",       offsetof(struct mpp_disp_layer_state, zpos),       true,  0 },
	[MPP_DISP_PROP_BLEND_MODE] = { "BLEND_MODE", offsetof(struct mpp_disp_layer_state, blend_mode), false, 0 },
	/* MPP_BUF handled before table lookup; .name stays NULL */
};

/**
 * mpp_disp_layer_set_property - Set a single layer property
 * @layer: Layer to modify
 * @prop:  Property identifier
 * @value: Property value (int32_t for signed props, uint32_t otherwise;
 *         for MPP_DISP_PROP_MPP_BUF cast to (struct mpp_buf *)(uintptr_t))
 *
 * Low-level property setter.  For bulk configuration prefer
 * mpp_disp_layer_configure().
 *
 * Return: 0 on success, negative errno on failure.
 */
int mpp_disp_layer_set_property(struct mpp_disp_layer *layer,
			       enum mpp_disp_layer_prop prop, uint64_t value)
{
	const struct layer_prop_handler *h;
	char *field;

	if (!layer || prop >= MPP_DISP_PROP_COUNT)
		return -EINVAL;

	if (prop == MPP_DISP_PROP_HW_LAYER_ID) {
		if (value >= MPP_DISP_MAX_GROUPS)
			return -EINVAL;
		layer->pending.pin_hw_layer = true;
		layer->pending.hw_layer_id = (uint8_t)value;
		return 0;
	}

	if (prop == MPP_DISP_PROP_MPP_BUF) {
		struct mpp_buf *buf = (struct mpp_buf *)(uintptr_t)value;
		int ret;

		if (!buf)
			return -EINVAL;

		ret = _set_active_buffer(layer, buf);
		if (ret < 0)
			return ret;

		layer->pending.buf_width  = buf->size.width;
		layer->pending.buf_height = buf->size.height;
		layer->pending.buf_format = util_format_to_drm_fourcc(buf->format);
		memcpy(layer->pending.buf_stride, buf->stride, sizeof(buf->stride));

		if (buf->crop_en) {
			layer->pending.src_x = (uint32_t)((uint64_t)buf->crop.x << 16);
			layer->pending.src_y = (uint32_t)((uint64_t)buf->crop.y << 16);
			layer->pending.src_w = (uint32_t)((uint64_t)buf->crop.width << 16);
			layer->pending.src_h = (uint32_t)((uint64_t)buf->crop.height << 16);

		} else {
			layer->pending.src_x = 0;
			layer->pending.src_y = 0;
			layer->pending.src_w = (uint32_t)((uint64_t)buf->size.width << 16);
			layer->pending.src_h = (uint32_t)((uint64_t)buf->size.height << 16);
		}

		layer->pending.flags |= MPP_DISP_STATE_FLAG_ENABLED;

		return 0;
	}

	h = &_prop_handlers[prop];
	if (!h->name)
		return -EINVAL;

	uint64_t v = value << h->shift;

	field = (char *)&layer->pending + h->offset;
	if (h->is_signed)
		*(int32_t *)field = (int32_t)v;
	else
		*(uint32_t *)field = (uint32_t)v;

	return 0;
}

/**
 * mpp_disp_layer_unset_property - Clear a layer property
 * @layer: Layer to modify
 * @prop:  Property to clear
 *
 * Currently supports clearing FB_ID and MPP_BUF, which disables the layer
 * (clears MPP_DISP_STATE_FLAG_ENABLED).
 *
 * Return: 0 on success, -EINVAL on invalid args, -ENOENT on unsupported prop.
 */
int mpp_disp_layer_unset_property(struct mpp_disp_layer *layer,
				 enum mpp_disp_layer_prop prop)
{
	const struct layer_prop_handler *h;
	char *field;

	if (!layer || prop >= MPP_DISP_PROP_COUNT)
		return -EINVAL;

	if (prop == MPP_DISP_PROP_HW_LAYER_ID) {
		layer->pending.pin_hw_layer = false;
		layer->pending.hw_layer_id = 0;
		return 0;
	}

	if (prop == MPP_DISP_PROP_MPP_BUF) {
		mpp_disp_layer_clear_fb(layer);
		layer->fb_changed = false;
		layer->pending.buf_width  = 0;
		layer->pending.buf_height = 0;
		layer->pending.buf_format = 0;
		memset(layer->pending.buf_stride, 0, sizeof(layer->pending.buf_stride));
		layer->pending.src_x = 0;
		layer->pending.src_y = 0;
		layer->pending.src_w = 0;
		layer->pending.src_h = 0;
		layer->pending.flags &= ~MPP_DISP_STATE_FLAG_ENABLED;
		return 0;
	}

	h = &_prop_handlers[prop];
	if (!h->name)
		return -ENOENT;

	field = (char *)&layer->pending + h->offset;
	if (h->is_signed)
		*(int32_t *)field = 0;
	else
		*(uint32_t *)field = 0;

	return 0;
}

/**
 * mpp_disp_layer_configure - Bulk-configure a layer from a config struct
 * @layer:  Layer to configure
 * @config: Configuration with buffer, geometry, zpos, blend_mode, flags
 *
 * Convenience wrapper that imports the DMA-BUF and sets all geometry,
 * buffer metadata, zpos, and blend_mode in one call.
 *
 * Return: 0 on success, negative errno on failure.
 */
int mpp_disp_layer_configure(struct mpp_disp_layer *layer,
			   const struct mpp_disp_layer_config *config)
{
	int ret;

	if (!layer || !config || !config->buf)
		return -EINVAL;

	if ((config->flags & MPP_DISP_CONFIG_PIN_HW_LAYER) &&
	    config->hw_layer_id >= MPP_DISP_MAX_GROUPS)
		return -EINVAL;

	ret = _set_active_buffer(layer, config->buf);
	if (ret < 0) {
		DISP_ERR("Failed to set active buffer: ret=%d\n", ret);
		return ret;
	}

	layer->pending.crtc_x     = config->dst.x;
	layer->pending.crtc_y     = config->dst.y;
	layer->pending.crtc_w     = config->dst.width;
	layer->pending.crtc_h     = config->dst.height;
	layer->pending.src_x      = (uint32_t)((uint64_t)config->src.x << 16);
	layer->pending.src_y      = (uint32_t)((uint64_t)config->src.y << 16);
	layer->pending.src_w      = (uint32_t)((uint64_t)config->src.width << 16);
	layer->pending.src_h      = (uint32_t)((uint64_t)config->src.height << 16);
	layer->pending.zpos       = config->zpos;
	layer->pending.buf_width  = config->buf->size.width;
	layer->pending.buf_height = config->buf->size.height;
	layer->pending.buf_format = util_format_to_drm_fourcc(config->buf->format);
	memcpy(layer->pending.buf_stride, config->buf->stride, sizeof(config->buf->stride));
	layer->pending.blend_mode = config->blend_mode;
	layer->pending.alpha_enable = config->alpha.enable;
	layer->pending.alpha_mode   = config->alpha.mode;
	layer->pending.alpha_value  = config->alpha.value;
	layer->pending.flags        = MPP_DISP_STATE_FLAG_ENABLED;

	if (config->flags & MPP_DISP_CONFIG_PIN_HW_LAYER) {
		layer->pending.pin_hw_layer = true;
		layer->pending.hw_layer_id = (uint8_t)config->hw_layer_id;
	} else {
		layer->pending.pin_hw_layer = false;
		layer->pending.hw_layer_id = 0;
	}

	return 0;
}

