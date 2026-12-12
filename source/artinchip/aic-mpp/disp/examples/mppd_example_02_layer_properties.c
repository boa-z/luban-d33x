/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_02_layer_properties.c - Configure a layer property by property
 *
 * Scenario:
 *   Show the same red rectangle as example 01, but configure it with
 *   mpp_disp_layer_set_property() instead of the bulk helper.  Then
 *   hide the layer with unset(MPP_BUF), show it again, and exit.
 *
 * API walkthrough:
 *   mpp_disp_layer_set_property()    one O(1) write per property
 *   mpp_disp_layer_unset_property()  clearing MPP_BUF disables the layer
 *
 * Property values:
 *   - CRTC_X/Y/W/H and SRC_X/Y/W/H are plain pixels.
 *   - ZPOS is the stacking order, larger is on top.
 *   - BLEND_MODE is enum mpp_disp_blend_mode.
 *   - MPP_BUF is a pointer to struct mpp_buf, passed as uint64_t.
 *
 * Run:
 *   ./mppd_example_02_layer_properties [drm-node-or-socket]
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "mpp_disp.h"
#include <dma_allocator.h>

#define RECT_W			320
#define RECT_H			200
#define HOLD_SECONDS		2
#define COLOR_RED		0xffff0000u

/*
 * Allocate an ARGB8888 DMA-BUF and fill it with a single color.
 * Not part of the disp API; see example 01 for the same helper.
 */
static int example_alloc_argb(int dma_fd, int width, int height,
			      uint32_t color, struct mpp_buf *buf)
{
	size_t size;
	uint8_t *pixels;
	int ret;
	int y, x;

	memset(buf, 0, sizeof(*buf));
	buf->fd[0] = buf->fd[1] = buf->fd[2] = -1;
	buf->size.width = width;
	buf->size.height = height;
	buf->format = MPP_FMT_ARGB_8888;
	buf->stride[0] = (unsigned int)width * 4;

	ret = mpp_buf_alloc(dma_fd, buf);
	if (ret < 0)
		return ret;

	size = (size_t)buf->stride[0] * height;
	pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
		      buf->fd[0], 0);
	if (pixels == MAP_FAILED) {
		ret = -errno;
		mpp_buf_free(buf);
		buf->fd[0] = buf->fd[1] = buf->fd[2] = -1;
		return ret;
	}

	for (y = 0; y < height; y++) {
		uint32_t *row = (uint32_t *)(pixels + (size_t)y * buf->stride[0]);

		for (x = 0; x < width; x++)
			row[x] = color;
	}

	munmap(pixels, size);
	return 0;
}

int main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : NULL;
	struct mpp_disp_device *dev = NULL;
	struct mpp_disp_output *output = NULL;
	struct mpp_disp_layer *layer = NULL;
	struct mpp_buf buf;
	struct mpp_size screen;
	int dma_fd = -1;
	int dst_x, dst_y;
	int ret;

	memset(&buf, 0, sizeof(buf));
	buf.fd[0] = buf.fd[1] = buf.fd[2] = -1;

	printf("mpp_disp example 02: layer properties\n");

	/* Step 1: open the device and bind the first CRTC. */
	dev = mpp_disp_device_create(node);
	if (!dev) {
		fprintf(stderr, "failed to create device (node=%s)\n",
			node ? node : "auto");
		return 1;
	}

	output = mpp_disp_output_create(dev, MPP_DISP_FIRST_CRTC);
	if (!output) {
		fprintf(stderr, "failed to create output\n");
		ret = 1;
		goto out_dev;
	}

	ret = mpp_disp_output_get_screen_size(output, &screen);
	if (ret < 0) {
		fprintf(stderr, "failed to get screen size: %s\n",
			strerror(-ret));
		goto out_output;
	}

	/* Step 2: allocate the frame buffer. */
	dma_fd = dmabuf_device_open();
	if (dma_fd < 0) {
		fprintf(stderr, "dmabuf_device_open failed: %s\n",
			strerror(-dma_fd));
		ret = dma_fd;
		goto out_output;
	}

	ret = example_alloc_argb(dma_fd, RECT_W, RECT_H, COLOR_RED, &buf);
	if (ret < 0) {
		fprintf(stderr, "failed to allocate ARGB buffer: %s\n",
			strerror(-ret));
		goto out_dma;
	}

	layer = mpp_disp_layer_create(output);
	if (!layer) {
		fprintf(stderr, "failed to create layer\n");
		ret = 1;
		goto out_buf;
	}

	/* Step 3: describe the layer one property at a time.
	 *
	 * MPP_BUF goes first: setting it also derives the default source
	 * rectangle from the buffer size, so any explicit SRC_* value must
	 * be written afterwards.
	 */
	dst_x = (screen.width - RECT_W) / 2;
	dst_y = (screen.height - RECT_H) / 2;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_MPP_BUF,
					  (uint64_t)(uintptr_t)&buf);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_CRTC_X, dst_x);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_CRTC_Y, dst_y);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_CRTC_W, RECT_W);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_CRTC_H, RECT_H);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_SRC_X, 0);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_SRC_Y, 0);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_SRC_W, RECT_W);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_SRC_H, RECT_H);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_ZPOS, 1);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_BLEND_MODE,
					  MPP_DISP_BLEND_COVERAGE);
	if (ret < 0)
		goto out_layer;

	/* Step 4: show the rectangle. */
	ret = mpp_disp_commit(output, 0);
	if (ret < 0) {
		fprintf(stderr, "commit failed: %s\n", strerror(-ret));
		goto out_layer;
	}
	printf("showing the rectangle for %d seconds\n", HOLD_SECONDS);
	sleep(HOLD_SECONDS);

	/* Step 5: disable the layer without destroying it.  Clearing
	 * MPP_BUF removes the buffer from the layer, so the next commit
	 * shows nothing for this layer.
	 */
	ret = mpp_disp_layer_unset_property(layer, MPP_DISP_PROP_MPP_BUF);
	if (ret < 0) {
		fprintf(stderr, "unset MPP_BUF failed: %s\n", strerror(-ret));
		goto out_layer;
	}

	ret = mpp_disp_commit(output, 0);
	if (ret < 0) {
		fprintf(stderr, "commit failed: %s\n", strerror(-ret));
		goto out_layer;
	}
	printf("layer hidden for %d seconds\n", HOLD_SECONDS);
	sleep(HOLD_SECONDS);

	/* Step 6: attach the buffer again to bring the layer back. */
	ret = mpp_disp_layer_set_property(layer, MPP_DISP_PROP_MPP_BUF,
					  (uint64_t)(uintptr_t)&buf);
	if (ret < 0)
		goto out_layer;

	ret = mpp_disp_commit(output, 0);
	if (ret < 0) {
		fprintf(stderr, "commit failed: %s\n", strerror(-ret));
		goto out_layer;
	}
	printf("layer visible again for %d seconds\n", HOLD_SECONDS);
	sleep(HOLD_SECONDS);
	ret = 0;

out_layer:
	mpp_disp_layer_destroy(layer);
out_buf:
	mpp_buf_free(&buf);
out_dma:
	dmabuf_device_close(dma_fd);
out_output:
	mpp_disp_output_destroy(output);
out_dev:
	mpp_disp_device_destroy(dev);
	return ret;
}
