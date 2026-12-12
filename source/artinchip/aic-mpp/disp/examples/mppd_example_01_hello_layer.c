/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_01_hello_layer.c - Minimal disp example
 *
 * Scenario:
 *   Show one opaque red rectangle in the middle of the first display
 *   for a few seconds, then exit.
 *
 * API walkthrough:
 *   mpp_disp_device_create()           open the display device
 *   mpp_disp_output_create()           bind an output to a CRTC
 *   mpp_disp_output_get_screen_size()  center the rectangle
 *   mpp_disp_layer_create()            create a virtual layer
 *   mpp_disp_layer_configure()         set buffer, geometry and z-order
 *   mpp_disp_commit()                  make the frame visible
 *
 * The file only uses the public headers mpp_disp.h and dma_allocator.h
 * and keeps every helper static, so it can be copied into another
 * project as-is.
 *
 * Run:
 *   ./mppd_example_01_hello_layer [drm-node-or-socket]
 *
 *   Without an argument the library auto-detects the mode: an existing
 *   /tmp/mpp_disp_server.sock selects IPC, otherwise /dev/dri/card0 is
 *   opened and commits happen in process (DIRECT).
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
#define DISPLAY_SECONDS		5
#define COLOR_RED		0xffff0000u

/*
 * Allocate an ARGB8888 DMA-BUF and fill it with a single color.
 *
 * This is not part of the disp API: it uses the generic MPP dma-buf
 * allocator (dma_allocator.h) to produce a buffer the display engine
 * can scan out.  Your application usually already has pixel data and
 * only needs mpp_buf to describe it.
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
	struct mpp_disp_layer_config config;
	struct mpp_buf buf;
	struct mpp_size screen;
	int dma_fd = -1;
	int ret;

	memset(&buf, 0, sizeof(buf));
	buf.fd[0] = buf.fd[1] = buf.fd[2] = -1;

	printf("mpp_disp example 01: hello layer\n");

	/* Step 1: open the display device. */
	dev = mpp_disp_device_create(node);
	if (!dev) {
		fprintf(stderr, "failed to create device (node=%s)\n",
			node ? node : "auto");
		return 1;
	}

	/* Step 2: bind an output to the first CRTC. */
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
	printf("screen: %dx%d\n", screen.width, screen.height);

	/* Step 3: allocate a DMA-BUF and fill it with one color. */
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

	/* Step 4: create a layer and describe what it should show. */
	layer = mpp_disp_layer_create(output);
	if (!layer) {
		fprintf(stderr, "failed to create layer\n");
		ret = 1;
		goto out_buf;
	}

	memset(&config, 0, sizeof(config));
	config.buf = &buf;
	config.dst.x = (screen.width - RECT_W) / 2;
	config.dst.y = (screen.height - RECT_H) / 2;
	config.dst.width = RECT_W;
	config.dst.height = RECT_H;
	config.src.width = RECT_W;
	config.src.height = RECT_H;
	config.zpos = 1;

	ret = mpp_disp_layer_configure(layer, &config);
	if (ret < 0) {
		fprintf(stderr, "failed to configure layer: %s\n",
			strerror(-ret));
		goto out_layer;
	}

	/* Step 5: commit.  This blocks until the frame reaches the screen. */
	ret = mpp_disp_commit(output, 0);
	if (ret < 0) {
		fprintf(stderr, "commit failed: %s\n", strerror(-ret));
		goto out_layer;
	}

	printf("displaying a %dx%d red rectangle for %d seconds\n",
	       RECT_W, RECT_H, DISPLAY_SECONDS);
	sleep(DISPLAY_SECONDS);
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
