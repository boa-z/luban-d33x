/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_07_multi_output.c - One application, two displays
 *
 * Scenario:
 *   Fill two screens with different colors.  Each CRTC gets its own
 *   output and layer; the two outputs are committed independently, so
 *   this is also the base for driving both screens from separate
 *   threads.
 *
 * API walkthrough:
 *   mpp_disp_device_get_crtc_id()  pick the N-th CRTC of the device
 *   mpp_disp_output_create()       one output per CRTC
 *   mpp_disp_commit()              commits are per output
 *
 * Run:
 *   ./mppd_example_07_multi_output [drm-node-or-socket]
 *
 * Returns 2 when the board does not provide two usable CRTCs.
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "mpp_disp.h"
#include <dma_allocator.h>

#define NUM_SCREENS		2
#define DISPLAY_SECONDS		5
#define COLOR_SCREEN0		0xffff0000u
#define COLOR_SCREEN1		0xff0000ffu

struct example_screen {
	struct mpp_disp_output *output;
	struct mpp_disp_layer *layer;
	struct mpp_buf buf;
};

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

/* Create an output bound to screen @index and fill it with one color. */
static int example_setup_screen(struct example_screen *screen,
				struct mpp_disp_device *dev, int dma_fd,
				int index, uint32_t color)
{
	struct mpp_disp_layer_config config;
	struct mpp_size size;
	uint32_t crtc_id;
	int ret;

	ret = mpp_disp_device_get_crtc_id(dev, 1u << index, &crtc_id);
	if (ret < 0) {
		fprintf(stderr, "screen %d: no CRTC available (%s)\n", index,
			strerror(-ret));
		return ret;
	}

	screen->output = mpp_disp_output_create(dev, crtc_id);
	if (!screen->output) {
		fprintf(stderr, "screen %d: failed to create output\n", index);
		return -ENODEV;
	}

	ret = mpp_disp_output_get_screen_size(screen->output, &size);
	if (ret < 0) {
		fprintf(stderr, "screen %d: no display mode (%s)\n", index,
			strerror(-ret));
		return ret;
	}
	printf("screen %d: crtc=%u %dx%d\n", index, crtc_id,
	       size.width, size.height);

	ret = example_alloc_argb(dma_fd, size.width, size.height, color,
				 &screen->buf);
	if (ret < 0) {
		fprintf(stderr, "screen %d: buffer allocation failed: %s\n",
			index, strerror(-ret));
		return ret;
	}

	screen->layer = mpp_disp_layer_create(screen->output);
	if (!screen->layer) {
		fprintf(stderr, "screen %d: failed to create layer\n", index);
		return -ENODEV;
	}

	memset(&config, 0, sizeof(config));
	config.buf = &screen->buf;
	config.dst.width = size.width;
	config.dst.height = size.height;
	config.src.width = size.width;
	config.src.height = size.height;
	config.zpos = 1;

	ret = mpp_disp_layer_configure(screen->layer, &config);
	if (ret < 0) {
		fprintf(stderr, "screen %d: configure failed: %s\n", index,
			strerror(-ret));
		return ret;
	}

	return 0;
}

int main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : NULL;
	struct mpp_disp_device *dev = NULL;
	struct example_screen screens[NUM_SCREENS];
	int dma_fd = -1;
	int ret;
	int i;

	for (i = 0; i < NUM_SCREENS; i++) {
		memset(&screens[i], 0, sizeof(screens[i]));
		screens[i].buf.fd[0] = -1;
		screens[i].buf.fd[1] = -1;
		screens[i].buf.fd[2] = -1;
	}

	printf("mpp_disp example 07: two outputs\n");

	/* Step 1: open the device and one dma-buf allocator. */
	dev = mpp_disp_device_create(node);
	if (!dev) {
		fprintf(stderr, "failed to create device (node=%s)\n",
			node ? node : "auto");
		return 1;
	}

	dma_fd = dmabuf_device_open();
	if (dma_fd < 0) {
		fprintf(stderr, "dmabuf_device_open failed: %s\n",
			strerror(-dma_fd));
		ret = dma_fd;
		goto out_dev;
	}

	/* Step 2: one output and one layer per CRTC. */
	ret = example_setup_screen(&screens[0], dev, dma_fd, 0, COLOR_SCREEN0);
	if (ret < 0)
		goto out_screens;

	ret = example_setup_screen(&screens[1], dev, dma_fd, 1, COLOR_SCREEN1);
	if (ret < 0) {
		/* Fewer than two CRTCs is a board limitation, not a bug. */
		if (ret == -ENOENT)
			ret = 2;
		goto out_screens;
	}

	/* Step 3: commit each output.  They are independent, so they can
	 * also be committed from different threads.
	 */
	for (i = 0; i < NUM_SCREENS; i++) {
		ret = mpp_disp_commit(screens[i].output, 0);
		if (ret < 0) {
			fprintf(stderr, "screen %d: commit failed: %s\n", i,
				strerror(-ret));
			goto out_screens;
		}
	}

	printf("both screens active for %d seconds\n", DISPLAY_SECONDS);
	sleep(DISPLAY_SECONDS);
	ret = 0;

out_screens:
	for (i = 0; i < NUM_SCREENS; i++)
		mpp_disp_layer_destroy(screens[i].layer);
	for (i = 0; i < NUM_SCREENS; i++) {
		if (screens[i].buf.fd[0] >= 0)
			mpp_buf_free(&screens[i].buf);
	}
	dmabuf_device_close(dma_fd);
	for (i = 0; i < NUM_SCREENS; i++)
		mpp_disp_output_destroy(screens[i].output);
out_dev:
	mpp_disp_device_destroy(dev);
	return ret;
}
