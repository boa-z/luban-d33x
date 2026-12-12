/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_06_async_callback.c - Asynchronous commit with a callback
 *
 * Scenario:
 *   Same frame loop as example 05, but completion is reported through
 *   a callback instead of an eventfd.  The callback runs in the
 *   library's internal completion thread.
 *
 * API walkthrough:
 *   mpp_disp_commit_async_cb()   queue a commit and register a callback
 *
 * The callback must stay short and must not call any commit API: it
 * runs on the thread that also drives the next completion.  Here it
 * stores the result and wakes the main thread through an eventfd
 * created by the application.  That eventfd is unrelated to the one
 * mpp_disp_commit_async() would return; it is just a convenient way to
 * hand control back to main().
 *
 * Run:
 *   ./mppd_example_06_async_callback [drm-node-or-socket]
 */

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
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

/* Written by the callback thread, read by the main thread after wakeup. */
static int g_done_fd = -1;
static volatile int g_cb_result;

static void on_commit_done(struct mpp_disp_device *dev, int result,
			   void *user_data)
{
	uint64_t value = 1;

	(void)dev;
	(void)user_data;

	g_cb_result = result;
	if (write(g_done_fd, &value, sizeof(value)) < 0)
		fprintf(stderr, "completion eventfd write failed: %s\n",
			strerror(errno));
}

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
	struct pollfd pfd;
	int dma_fd = -1;
	int ret;
	int i;

	for (i = 0; i < 2; i++) {
		memset(&bufs[i], 0, sizeof(bufs[i]));
		bufs[i].fd[0] = bufs[i].fd[1] = bufs[i].fd[2] = -1;
	}

	printf("mpp_disp example 06: async commit with callback\n");

	g_done_fd = eventfd(0, EFD_CLOEXEC);
	if (g_done_fd < 0) {
		fprintf(stderr, "eventfd failed: %s\n", strerror(errno));
		return 1;
	}

	/* Step 1: device, output, screen size. */
	dev = mpp_disp_device_create(node);
	if (!dev) {
		fprintf(stderr, "failed to create device (node=%s)\n",
			node ? node : "auto");
		ret = 1;
		goto out_fd;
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

	/* Step 2: submit and wait for the callback, one frame at a time. */
	pfd.fd = g_done_fd;
	pfd.events = POLLIN;
	pfd.revents = 0;

	printf("submitting %d frames with callback notification\n", FRAMES);

	for (i = 0; i < FRAMES; i++) {
		uint64_t value;
		int pret;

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

		g_cb_result = 0;
		ret = mpp_disp_commit_async_cb(output, 0, on_commit_done, NULL);
		if (ret < 0) {
			fprintf(stderr, "commit_async_cb failed: %s\n",
				strerror(-ret));
			break;
		}

		do {
			pret = poll(&pfd, 1, TIMEOUT_MS);
		} while (pret < 0 && errno == EINTR);

		if (pret == 0) {
			fprintf(stderr, "frame %d: callback timeout\n", i + 1);
			ret = -ETIMEDOUT;
			break;
		}
		if (pret < 0) {
			ret = -errno;
			fprintf(stderr, "poll failed: %s\n", strerror(-ret));
			break;
		}

		if (read(g_done_fd, &value, sizeof(value)) < 0) {
			ret = -errno;
			fprintf(stderr, "eventfd read failed: %s\n",
				strerror(-ret));
			break;
		}

		if (g_cb_result < 0) {
			ret = g_cb_result;
			fprintf(stderr, "frame %d: callback reported %s\n",
				i + 1, strerror(-ret));
			break;
		}

		printf("frame %3d: done\n", i + 1);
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
out_fd:
	close(g_done_fd);
	return ret;
}
