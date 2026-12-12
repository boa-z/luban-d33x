/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 *
 * mppd_example_03_dual_layer_blend.c - Two layers, z-order and alpha blending
 *
 * Scenario:
 *   A full-screen NV12 background with diagonal stripes and a
 *   semi-transparent ARGB window on top of it.  This is the usual
 *   layout of a video player: video below, UI above.  The stripes make
 *   it obvious that the window blends with the background instead of
 *   covering it.
 *
 * API walkthrough:
 *   - two independent mpp_disp_layer objects on the same output
 *   - config.zpos decides the stacking order (larger is on top)
 *   - config.alpha.enable = 1 with pixel alpha mode makes the
 *     layer blend using the per-pixel alpha in the ARGB buffer
 *
 * Buffer formats:
 *   MPP_FMT_NV12       two-plane YUV 4:2:0, the common video format
 *   MPP_FMT_ARGB_8888  one 32-bit plane, 0xAARRGGBB in memory
 *
 * Run:
 *   ./mppd_example_03_dual_layer_blend [drm-node-or-socket]
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <drm/artinchip_drm.h>

#include "mpp_disp.h"
#include <dma_allocator.h>

#define WIN_W			320
#define WIN_H			200
#define DISPLAY_SECONDS		5

/* Diagonal stripe background, BT.601 limited range. */
#define BG_STRIPE_W		64
#define BG_Y_LOW		32
#define BG_Y_HIGH		224
#define BG_U			0x80
#define BG_V			0x80

/* Red at alpha 50/255 (~20% opaque), straight (not premultiplied). */
#define COLOR_RED_HALF		0x32ff0000u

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

/*
 * Fill the Y plane with 45-degree stripes.  (x + y) makes the stripe
 * boundary run from the top-left to the bottom-right corner.
 */
static void fill_y_stripes(uint8_t *plane, int stride, int width, int height)
{
	int x, y;

	for (y = 0; y < height; y++) {
		uint8_t *row = plane + (size_t)y * stride;

		for (x = 0; x < width; x++)
			row[x] = (((x + y) / BG_STRIPE_W) & 1) ?
				 BG_Y_HIGH : BG_Y_LOW;
	}
}

/*
 * Allocate a two-plane NV12 DMA-BUF.  The Y plane carries diagonal
 * stripes; the UV plane is interleaved: U, V, U, V, ...
 */
static int example_alloc_nv12(int dma_fd, int width, int height,
			      uint8_t u_value, uint8_t v_value,
			      struct mpp_buf *buf)
{
	int y_size;
	int uv_size;
	uint8_t *plane;
	int ret;
	int i;

	memset(buf, 0, sizeof(*buf));
	buf->fd[0] = buf->fd[1] = buf->fd[2] = -1;
	buf->size.width = width;
	buf->size.height = height;
	buf->format = MPP_FMT_NV12;
	buf->stride[0] = (unsigned int)width;

	ret = mpp_buf_alloc(dma_fd, buf);
	if (ret < 0)
		return ret;

	y_size = (int)buf->stride[0] * height;
	uv_size = y_size / 2;

	plane = mmap(NULL, y_size, PROT_READ | PROT_WRITE, MAP_SHARED,
		     buf->fd[0], 0);
	if (plane == MAP_FAILED) {
		ret = -errno;
		goto err_free;
	}
	fill_y_stripes(plane, buf->stride[0], width, height);
	munmap(plane, y_size);

	plane = mmap(NULL, uv_size, PROT_READ | PROT_WRITE, MAP_SHARED,
		     buf->fd[1], 0);
	if (plane == MAP_FAILED) {
		ret = -errno;
		goto err_free;
	}
	for (i = 0; i < uv_size; i += 2) {
		plane[i] = u_value;
		plane[i + 1] = v_value;
	}
	munmap(plane, uv_size);

	return 0;

err_free:
	mpp_buf_free(buf);
	buf->fd[0] = buf->fd[1] = buf->fd[2] = -1;
	return ret;
}

int main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : NULL;
	struct mpp_disp_device *dev = NULL;
	struct mpp_disp_output *output = NULL;
	struct mpp_disp_layer *bg_layer = NULL;
	struct mpp_disp_layer *fg_layer = NULL;
	struct mpp_disp_layer_config config;
	struct mpp_buf bg_buf;
	struct mpp_buf fg_buf;
	struct mpp_size screen;
	int dma_fd = -1;
	int ret;

	memset(&bg_buf, 0, sizeof(bg_buf));
	bg_buf.fd[0] = bg_buf.fd[1] = bg_buf.fd[2] = -1;
	memset(&fg_buf, 0, sizeof(fg_buf));
	fg_buf.fd[0] = fg_buf.fd[1] = fg_buf.fd[2] = -1;

	printf("mpp_disp example 03: dual layer alpha blending\n");

	/* Step 1: open the device, bind the first CRTC. */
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

	/* Step 2: background layer, full screen NV12, z-order 1. */
	ret = example_alloc_nv12(dma_fd, screen.width, screen.height,
				 BG_U, BG_V, &bg_buf);
	if (ret < 0) {
		fprintf(stderr, "failed to allocate NV12 buffer: %s\n",
			strerror(-ret));
		goto out_dma;
	}

	bg_layer = mpp_disp_layer_create(output);
	if (!bg_layer) {
		fprintf(stderr, "failed to create background layer\n");
		ret = 1;
		goto out_bg_buf;
	}

	memset(&config, 0, sizeof(config));
	config.buf = &bg_buf;
	config.dst.width = screen.width;
	config.dst.height = screen.height;
	config.src.width = screen.width;
	config.src.height = screen.height;
	config.zpos = 1;

	ret = mpp_disp_layer_configure(bg_layer, &config);
	if (ret < 0) {
		fprintf(stderr, "failed to configure background: %s\n",
			strerror(-ret));
		goto out_bg_layer;
	}

	/* Step 3: foreground window, ARGB at alpha 50/255, z-order 2. */
	ret = example_alloc_argb(dma_fd, WIN_W, WIN_H, COLOR_RED_HALF, &fg_buf);
	if (ret < 0) {
		fprintf(stderr, "failed to allocate ARGB buffer: %s\n",
			strerror(-ret));
		goto out_bg_layer;
	}

	fg_layer = mpp_disp_layer_create(output);
	if (!fg_layer) {
		fprintf(stderr, "failed to create foreground layer\n");
		ret = 1;
		goto out_fg_buf;
	}

	memset(&config, 0, sizeof(config));
	config.buf = &fg_buf;
	config.dst.x = (screen.width - WIN_W) / 2;
	config.dst.y = (screen.height - WIN_H) / 2;
	config.dst.width = WIN_W;
	config.dst.height = WIN_H;
	config.src.width = WIN_W;
	config.src.height = WIN_H;
	config.zpos = 2;
	/* Use the per-pixel alpha carried in the ARGB buffer. */
	config.alpha.enable = 1;
	config.alpha.mode = DRM_ARTINCHIP_PIXEL_ALPHA_MODE;

	ret = mpp_disp_layer_configure(fg_layer, &config);
	if (ret < 0) {
		fprintf(stderr, "failed to configure foreground: %s\n",
			strerror(-ret));
		goto out_fg_layer;
	}

	/* Step 4: both layers belong to the same output, so one commit
	 * makes them visible together.
	 */
	ret = mpp_disp_commit(output, 0);
	if (ret < 0) {
		fprintf(stderr, "commit failed: %s\n", strerror(-ret));
		goto out_fg_layer;
	}

	printf("showing NV12 background with a blended ARGB window for %d seconds\n",
	       DISPLAY_SECONDS);
	sleep(DISPLAY_SECONDS);
	ret = 0;

out_fg_layer:
	mpp_disp_layer_destroy(fg_layer);
out_fg_buf:
	mpp_buf_free(&fg_buf);
out_bg_layer:
	mpp_disp_layer_destroy(bg_layer);
out_bg_buf:
	mpp_buf_free(&bg_buf);
out_dma:
	dmabuf_device_close(dma_fd);
out_output:
	mpp_disp_output_destroy(output);
out_dev:
	mpp_disp_device_destroy(dev);
	return ret;
}
