/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_04_double_buffer.c - Animated frame loop with two buffers
 *
 * Scenario:
 *   A static square in the middle of the screen.  Two buffers, red and
 *   green, alternate with a 150 ms pause after each commit, which is the
 *   minimal double-buffering pattern used by a video or UI renderer:
 *   configure the layer, commit, wait for the frame, then reuse the
 *   other buffer.
 *
 * API walkthrough:
 *   mpp_disp_layer_add_mpp_buf()     pre-import buffers before the loop
 *   mpp_disp_layer_configure()       point the layer at the next buffer
 *   mpp_disp_commit()                blocks until the frame is on screen
 *   mpp_disp_layer_remove_mpp_buf()  evict buffers when the loop ends
 *
 * Why pre-import: add_mpp_buf() performs the expensive DMA-BUF to DRM
 * framebuffer import ahead of time.  Reusing those buffers in the loop
 * then only updates plane properties.
 *
 * Run:
 *   ./mppd_example_04_double_buffer [drm-node-or-socket]
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "mpp_disp.h"
#include <dma_allocator.h>

#define NUM_BUFS		2
#define RECT_W			200
#define RECT_H			200
#define FRAMES			50
#define FRAME_DELAY_US		150000

#define COLOR_RED		0xffff0000u
#define COLOR_GREEN		0xff00ff00u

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
	struct mpp_disp_layer_config config;
	struct mpp_buf bufs[NUM_BUFS];
	struct mpp_size screen;
	int dma_fd = -1;
	int ret;
	int i;

	for (i = 0; i < NUM_BUFS; i++) {
		memset(&bufs[i], 0, sizeof(bufs[i]));
		bufs[i].fd[0] = bufs[i].fd[1] = bufs[i].fd[2] = -1;
	}

	printf("mpp_disp example 04: frame loop, %d frames\n", FRAMES);

	/* Step 1: device, output, screen size. */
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

	dma_fd = dmabuf_device_open();
	if (dma_fd < 0) {
		fprintf(stderr, "dmabuf_device_open failed: %s\n",
			strerror(-dma_fd));
		ret = dma_fd;
		goto out_output;
	}

	/* Step 2: allocate the two alternating buffers. */
	ret = example_alloc_argb(dma_fd, RECT_W, RECT_H, COLOR_RED, &bufs[0]);
	if (ret < 0) {
		fprintf(stderr, "failed to allocate buffer 0: %s\n",
			strerror(-ret));
		goto out_dma;
	}

	ret = example_alloc_argb(dma_fd, RECT_W, RECT_H, COLOR_GREEN, &bufs[1]);
	if (ret < 0) {
		fprintf(stderr, "failed to allocate buffer 1: %s\n",
			strerror(-ret));
		goto out_bufs;
	}

	layer = mpp_disp_layer_create(output);
	if (!layer) {
		fprintf(stderr, "failed to create layer\n");
		ret = 1;
		goto out_bufs;
	}

	/* Step 3: pre-import both buffers so the loop only updates state. */
	for (i = 0; i < NUM_BUFS; i++) {
		ret = mpp_disp_layer_add_mpp_buf(layer, &bufs[i]);
		if (ret < 0) {
			fprintf(stderr, "add_mpp_buf(%d) failed: %s\n", i,
				strerror(-ret));
			goto out_layer;
		}
	}

	/* Step 4: frame loop.  commit() waits for this frame's flip, then
	 * the delay sets a pace slow enough for the eye to follow.
	 */
	printf("alternating red/green %dx%d buffers for %d frames\n",
	       RECT_W, RECT_H, FRAMES);

	for (i = 0; i < FRAMES; i++) {
		struct mpp_buf *frame_buf = &bufs[i % NUM_BUFS];

		memset(&config, 0, sizeof(config));
		config.buf = frame_buf;
		config.dst.x = (screen.width - RECT_W) / 2;
		config.dst.y = (screen.height - RECT_H) / 2;
		config.dst.width = RECT_W;
		config.dst.height = RECT_H;
		config.src.width = RECT_W;
		config.src.height = RECT_H;
		config.zpos = 1;

		ret = mpp_disp_layer_configure(layer, &config);
		if (ret < 0) {
			fprintf(stderr, "configure failed: %s\n", strerror(-ret));
			goto out_layer;
		}

		ret = mpp_disp_commit(output, 0);
		if (ret < 0) {
			fprintf(stderr, "commit failed: %s\n", strerror(-ret));
			goto out_layer;
		}

		/* Hold each color long enough for the eye to see it. */
		usleep(FRAME_DELAY_US);
	}

	/* Step 5: stop the layer, then evict the pre-imported buffers. */
	mpp_disp_layer_unset_property(layer, MPP_DISP_PROP_MPP_BUF);
	mpp_disp_commit(output, 0);

	for (i = 0; i < NUM_BUFS; i++) {
		ret = mpp_disp_layer_remove_mpp_buf(layer, &bufs[i]);
		if (ret < 0)
			fprintf(stderr, "remove_mpp_buf(%d): %s\n", i,
				strerror(-ret));
	}
	ret = 0;

out_layer:
	mpp_disp_layer_destroy(layer);
out_bufs:
	for (i = 0; i < NUM_BUFS; i++) {
		if (bufs[i].fd[0] >= 0)
			mpp_buf_free(&bufs[i]);
	}
out_dma:
	dmabuf_device_close(dma_fd);
out_output:
	mpp_disp_output_destroy(output);
out_dev:
	mpp_disp_device_destroy(dev);
	return ret;
}
