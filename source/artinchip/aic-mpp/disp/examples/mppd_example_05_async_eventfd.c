/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_05_async_eventfd.c - Asynchronous commit with eventfd
 *
 * Scenario:
 *   Submit frames without blocking in mpp_disp_commit_async(), then
 *   wait for completion on the returned eventfd.  The eventfd becomes
 *   readable when the frame has been shown (page flip in DIRECT mode,
 *   server ack in IPC mode).
 *
 * API walkthrough:
 *   mpp_disp_commit_async()      queue a commit, get an eventfd back
 *   mpp_disp_eventfd_status()    non-blocking completion check
 *   mpp_disp_eventfd_wait()      block until completion (closes the fd)
 *
 * Rule: at most one commit per output may be in flight.  The next
 * commit_async() on the same output returns -EBUSY until the previous
 * one has completed, so this example waits after every submit.
 *
 * Run:
 *   ./mppd_example_05_async_eventfd [drm-node-or-socket]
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
#define FRAMES			30
#define TIMEOUT_MS		1000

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
	struct mpp_buf bufs[2];
	struct mpp_size screen;
	int dma_fd = -1;
	int ret;
	int i;

	for (i = 0; i < 2; i++) {
		memset(&bufs[i], 0, sizeof(bufs[i]));
		bufs[i].fd[0] = bufs[i].fd[1] = bufs[i].fd[2] = -1;
	}

	printf("mpp_disp example 05: async commit with eventfd\n");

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

	/* Step 2: submit and wait, one frame at a time. */
	printf("submitting %d frames asynchronously\n", FRAMES);

	for (i = 0; i < FRAMES; i++) {
		int event_fd = -1;
		int status;

		memset(&config, 0, sizeof(config));
		config.buf = &bufs[i % 2];
		config.dst.x = (screen.width - RECT_W) / 2;
		config.dst.y = (screen.height - RECT_H) / 2;
		config.dst.width = RECT_W;
		config.dst.height = RECT_H;
		config.src.width = RECT_W;
		config.src.height = RECT_H;
		config.zpos = 1;

		ret = mpp_disp_layer_configure(layer, &config);
		if (ret < 0) {
			fprintf(stderr, "configure failed: %s\n",
				strerror(-ret));
			break;
		}

		ret = mpp_disp_commit_async(output, 0, &event_fd);
		if (ret < 0) {
			fprintf(stderr, "commit_async failed: %s\n",
				strerror(-ret));
			break;
		}

		/* Non-blocking check: 0 = still pending, 1 = done. */
		status = mpp_disp_eventfd_status(event_fd);
		printf("frame %3d: status=%d", i + 1, status);

		/* Block until the frame is complete.  On success this
		 * closes event_fd and releases the in-flight slot.
		 */
		ret = mpp_disp_eventfd_wait(dev, event_fd, TIMEOUT_MS);
		if (ret < 0) {
			printf("\n");
			fprintf(stderr, "eventfd_wait failed: %s\n",
				strerror(-ret));
			/* On timeout the fd is not consumed; close it here. */
			if (ret == -ETIMEDOUT)
				close(event_fd);
			break;
		}
		printf(" -> done\n");
	}

	if (i == FRAMES)
		ret = 0;

	mpp_disp_layer_destroy(layer);
out_bufs:
	for (i = 0; i < 2; i++) {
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
