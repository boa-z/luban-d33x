/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <sys/mman.h>
#include "mpp_ge.h"
#include "vg_drm.h"
#include "dma_allocator.h"
#include "image_array.h"
#include "ge_mem.h"

#define IMAGE_W  240
#define IMAGE_H  120

extern const image_dsc_t alpha_baby_card_240x120;

static int dma_buf_mmap(struct mpp_buf *buf, void *map[])
{
	int i;

	for (i = 0; i < 3; i++) {
		if (buf->fd[i] < 0) {
			map[i] = NULL;
			continue;
		}

		size_t map_size = buf->stride[i] * buf->size.height;
		void *map_mem = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, buf->fd[i], 0);
		if (map_mem == MAP_FAILED) {
			printf("mmap error for fd[%d]\n", i);
			map[i] = NULL;
			return (i == 0) ? -1 : 0;
		}

		memset(map_mem, 0x0, map_size);
		dmabuf_sync(buf->fd[i], CACHE_FLUSH);
		map[i] = map_mem;
	}

	return 0;
}

static void dma_buf_unmap(struct mpp_buf *buf, void *map[])
{
	int i;

	if (!buf || !map)
		return;

	for (i = 0; i < 3; i++) {
		if (map[i] && buf->fd[i] >= 0) {
			size_t map_size = buf->stride[i] * buf->size.height;
			munmap(map[i], map_size);
			map[i] = NULL;
		}
	}
}

static void drm_clear_screen(struct mpp_ge *ge, struct mpp_buf *dst)
{
	struct ge_fillrect fill = {0};
	fill.type = GE_NO_GRADIENT;
	fill.start_color = 0xFF000000;
	fill.dst_buf = *dst;
	fill.dst_buf.crop_en = 0;

	mpp_ge_fillrect(ge, &fill);
	mpp_ge_emit(ge);
	mpp_ge_sync(ge);
}

void show_usage(char *program_name)
{
	printf("Usage: %s [options]\n", program_name);
	printf("Options:\n");
	printf("  --src-x <int>            Source crop x (default 0)\n");
	printf("  --src-y <int>            Source crop y (default 0)\n");
	printf("  --src-w <int>            Source crop width (default 240)\n");
	printf("  --src-h <int>            Source crop height (default 120)\n");
	printf("  --dst-x <int>            Dest crop x (default 0)\n");
	printf("  --dst-y <int>            Dest crop y (default 0)\n");
	printf("  --dst-w <int>            Dest crop width (default 240)\n");
	printf("  --dst-h <int>            Dest crop height (default 120)\n");
	printf("  --rotate <0-3>           Rotation (0:0, 1:90, 2:180, 3:270, default 0)\n");
	printf("  --flip-h                 Horizontal flip\n");
	printf("  --flip-v                 Vertical flip\n");
	printf("  --alpha-en               Enable alpha blending\n");
	printf("  --dither-en              Enable dither\n");
	printf("  --help                   Show this help message\n");
	printf("Note: with rotate 90/270, --dst-w/--dst-h must be the rotated output size\n");
	printf("      (src 240x120 + rotate 90 -> --dst-w 120 --dst-h 240)\n");
}

int main(int argc, char **argv)
{
	enum {
		OPT_SRC_X = 256, OPT_SRC_Y, OPT_SRC_W, OPT_SRC_H,
		OPT_DST_X, OPT_DST_Y, OPT_DST_W, OPT_DST_H,
		OPT_ROTATE, OPT_FLIP_H, OPT_FLIP_V,
		OPT_ALPHA_EN, OPT_DITHER_EN,
	};

	struct mpp_ge *ge = NULL;
	struct ge_buf *src = NULL;
	struct mpp_buf dst = {0};
	drm_dev_t drm_dev = {0};
	void *src_map[3] = {NULL};

	int src_x = 0, src_y = 0, src_w = IMAGE_W, src_h = IMAGE_H;
	int dst_x = 0, dst_y = 0, dst_w = IMAGE_W, dst_h = IMAGE_H;
	int rotate = 0, flip_h = 0, flip_v = 0;
	int alpha_en = 0, dither_en = 0;

	static struct option long_options[] = {
		{"src-x", required_argument, 0, OPT_SRC_X},
		{"src-y", required_argument, 0, OPT_SRC_Y},
		{"src-w", required_argument, 0, OPT_SRC_W},
		{"src-h", required_argument, 0, OPT_SRC_H},
		{"dst-x", required_argument, 0, OPT_DST_X},
		{"dst-y", required_argument, 0, OPT_DST_Y},
		{"dst-w", required_argument, 0, OPT_DST_W},
		{"dst-h", required_argument, 0, OPT_DST_H},
		{"rotate", required_argument, 0, OPT_ROTATE},
		{"flip-h", no_argument, 0, OPT_FLIP_H},
		{"flip-v", no_argument, 0, OPT_FLIP_V},
		{"alpha-en", no_argument, 0, OPT_ALPHA_EN},
		{"dither-en", no_argument, 0, OPT_DITHER_EN},
		{"help", no_argument, 0, 'h'},
		{0, 0, 0, 0}
	};

	int opt;
	while ((opt = getopt_long(argc, argv, "h", long_options, NULL)) != -1) {
		switch (opt) {
		case OPT_SRC_X:
			src_x = atoi(optarg);
			break;
		case OPT_SRC_Y:
			src_y = atoi(optarg);
			break;
		case OPT_SRC_W:
			src_w = atoi(optarg);
			break;
		case OPT_SRC_H:
			src_h = atoi(optarg);
			break;
		case OPT_DST_X:
			dst_x = atoi(optarg);
			break;
		case OPT_DST_Y:
			dst_y = atoi(optarg);
			break;
		case OPT_DST_W:
			dst_w = atoi(optarg);
			break;
		case OPT_DST_H:
			dst_h = atoi(optarg);
			break;
		case OPT_ROTATE:
			rotate = atoi(optarg);
			break;
		case OPT_FLIP_H:
			flip_h = 1;
			break;
		case OPT_FLIP_V:
			flip_v = 1;
			break;
		case OPT_ALPHA_EN:
			alpha_en = 1;
			break;
		case OPT_DITHER_EN:
			dither_en = 1;
			break;
		case 'h':
		default:
			show_usage(argv[0]);
			return 0;
		}
	}

	if (rotate < 0 || rotate > 3) {
		printf("Invalid rotate: %d (0-3)\n", rotate);
		return -1;
	}
	if (src_x < 0 || src_y < 0 || src_w <= 0 || src_h <= 0 ||
	    src_x + src_w > IMAGE_W || src_y + src_h > IMAGE_H) {
		printf("Invalid src crop: (%d,%d,%d,%d) exceeds %dx%d\n",
		       src_x, src_y, src_w, src_h, IMAGE_W, IMAGE_H);
		return -1;
	}
	if (dst_x < 0 || dst_y < 0 || dst_w <= 0 || dst_h <= 0) {
		printf("Invalid dst crop: (%d,%d,%d,%d)\n", dst_x, dst_y, dst_w, dst_h);
		return -1;
	}

	memset(&dst, 0, sizeof(dst));
	dst.fd[0] = -1;
	dst.fd[1] = -1;
	dst.fd[2] = -1;

	ge = mpp_ge_open();
	if (!ge) {
		printf("Failed to open ge adapter\n");
		goto cleanup;
	}
	if (ge_dmabuf_open() != 0) {
		printf("Failed to open dma heap\n");
		goto cleanup;
	}

	src = ge_buf_malloc(IMAGE_W, IMAGE_H, MPP_FMT_ARGB_8888);
	if (!src) {
		printf("Failed to allocate source buffer\n");
		goto cleanup;
	}

	if (dma_buf_mmap(&src->buf, src_map) != 0) {
		printf("Failed to map buffer memory\n");
		goto cleanup;
	}

	if (image_array_read(&alpha_baby_card_240x120, src_map[0],
	                      src->buf.size.height * src->buf.stride[0]) != 0) {
		printf("Failed to load source image\n");
		goto cleanup;
	}
	dmabuf_sync(src->buf.fd[0], CACHE_FLUSH);

	if (mpp_ge_add_dmabuf(ge, src->buf.fd[0]) != 0) {
		printf("Failed to add DMA FD for src\n");
		goto cleanup;
	}

	if (drm_device_open(&drm_dev, "/dev/dri/card0", -1) != 0) {
		printf("Failed to open DRM device\n");
		goto cleanup;
	}

	if (drm_buffer_to_mpp_buffer(&drm_dev, 0, &dst) != 0) {
		printf("Failed to convert DRM buffer to MPP buffer\n");
		goto cleanup;
	}

	if (mpp_ge_add_dmabuf(ge, dst.fd[0]) != 0) {
		printf("Failed to add DMA FD for dst\n");
		goto cleanup;
	}

	if (dst_x + dst_w > dst.size.width || dst_y + dst_h > dst.size.height) {
		printf("Invalid dst crop: (%d,%d,%d,%d) exceeds screen %dx%d\n",
		       dst_x, dst_y, dst_w, dst_h, dst.size.width, dst.size.height);
		goto cleanup;
	}

	drm_clear_screen(ge, &dst);

	struct ge_bitblt blt = {0};
	blt.src_buf = src->buf;
	blt.src_buf.crop_en = 1;
	blt.src_buf.crop.x = src_x;
	blt.src_buf.crop.y = src_y;
	blt.src_buf.crop.width = src_w;
	blt.src_buf.crop.height = src_h;

	blt.dst_buf = dst;
	blt.dst_buf.crop_en = 1;
	blt.dst_buf.crop.x = dst_x;
	blt.dst_buf.crop.y = dst_y;
	blt.dst_buf.crop.width = dst_w;
	blt.dst_buf.crop.height = dst_h;

	blt.ctrl.alpha_en = alpha_en;
	blt.ctrl.dither_en = dither_en;
	blt.ctrl.flags = rotate;
	if (flip_h)
		blt.ctrl.flags |= MPP_FLIP_H;
	if (flip_v)
		blt.ctrl.flags |= MPP_FLIP_V;

	mpp_ge_bitblt(ge, &blt);
	mpp_ge_emit(ge);
	mpp_ge_sync(ge);

	printf("=== bitblt params ===\n");
	printf("src crop: x=%d y=%d w=%d h=%d\n", src_x, src_y, src_w, src_h);
	printf("dst crop: x=%d y=%d w=%d h=%d\n", dst_x, dst_y, dst_w, dst_h);
	printf("flags: rotate=%d flip_h=%d flip_v=%d (0x%08x)\n",
	       rotate, flip_h, flip_v, blt.ctrl.flags);
	printf("alpha: en=%d\n", alpha_en);
	printf("dither: en=%d\n", dither_en);

	if (drm_buffer_flush(&drm_dev, 0) != 0)
		printf("Failed to flush buffer\n");
	if (drm_wait_vsync(&drm_dev) != 0)
		printf("Failed to wait for vsync\n");

	printf("Test completed successfully. Press Enter to exit...\n");
	getchar();

cleanup:
	if (ge && dst.fd[0] >= 0)
		mpp_ge_rm_dmabuf(ge, dst.fd[0]);
	if (src) {
		if (ge)
			mpp_ge_rm_dmabuf(ge, src->buf.fd[0]);
		dma_buf_unmap(&src->buf, src_map);
		ge_buf_free(src);
	}
	ge_dmabuf_close();
	drm_device_close(&drm_dev);
	if (ge)
		mpp_ge_close(ge);

	return 0;
}
