// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co.,Ltd
 *
 *  author: <jianye.liang@artinchip.com>
 *  Desc: Picture decode test
 */

#include <common.h>
#include <command.h>
#include <dm.h>
#include <fs.h>
#include <cpu_func.h>
#include <malloc.h>
#include <video.h>
#include <artinchip_ve.h>

#define OUTPUT_FILENAME	"decoded.raw"

extern void *g_fallback_buf;
extern unsigned int g_fallback_size;

static void print_info(unsigned int w, unsigned int h, const char *fmt,
		       unsigned int data_size)
{
	printf("===== Decoded Image Info =====\n");
	printf("  Resolution : %u x %u\n", w, h);
	printf("  Format     : %s\n", fmt);
	printf("  Data size  : %u bytes (%u.%02u MB)\n",
	       data_size, data_size / (1024 * 1024),
	       (data_size % (1024 * 1024)) * 100 / (1024 * 1024));
	printf("==============================\n\n");
}

static int save_to_sd(void *buf, unsigned int size)
{
	loff_t actwrite;
	int ret;

	ret = fs_set_blk_dev("mmc", "1:1", FS_TYPE_ANY);
	if (ret)
		ret = fs_set_blk_dev("mmc", "0:1", FS_TYPE_ANY);
	if (ret) {
		pr_err("Failed to access SD card (ret=%d)\n", ret);
		return ret;
	}

	printf("Saving to '%s'...\n", OUTPUT_FILENAME);
	ret = fs_write(OUTPUT_FILENAME, (ulong)(uintptr_t)buf, 0, size, &actwrite);
	if (ret)
		pr_err("Failed to write file (ret=%d)\n", ret);
	else
		printf("Saved %llu bytes to '%s'\n", actwrite, OUTPUT_FILENAME);
	return ret;
}

static int do_pic_test(struct cmd_tbl *cmdtp, int flag, int argc,
		       char *const argv[])
{
	struct video_priv *uc_priv;
	struct udevice *vdev;
	unsigned long addr;
	unsigned int size, w, h;
	unsigned char *p;
	void *save_buf;
	unsigned int save_size;
	int ret;

	if (argc < 3)
		return CMD_RET_USAGE;

	addr = hextoul(argv[1], NULL);
	size = hextoul(argv[2], NULL);
	p = (unsigned char *)(uintptr_t)addr;

	if (size < 4) {
		pr_err("Error: size too small\n");
		return CMD_RET_FAILURE;
	}

	if (p[0] != 0x89 || p[1] != 'P' || p[2] != 'N' || p[3] != 'G') {
		pr_err("Not a valid PNG file\n");
		return CMD_RET_FAILURE;
	}

	w = (p[16] << 24) | (p[17] << 16) | (p[18] << 8) | p[19];
	h = (p[20] << 24) | (p[21] << 16) | (p[22] << 8) | p[23];
	printf("PNG: %u x %u\n", w, h);

	ret = aic_png_decode((void *)(uintptr_t)addr, size);
	if (ret) {
		pr_err("PNG decode failed: %d\n", ret);
		return CMD_RET_FAILURE;
	}
	printf("PNG decode succeeded\n");

	/* Prefer framebuffer, fall back to decoder-allocated temp buffer */
	ret = uclass_first_device(UCLASS_VIDEO, &vdev);
	if (!ret) {
		uc_priv = dev_get_uclass_priv(vdev);
		if (uc_priv && uc_priv->fb) {
			const char *fb_fmt = "RGB888";

			if (uc_priv->line_length / uc_priv->xsize == 4)
				fb_fmt = "ARGB8888";
			invalidate_dcache_range((uintptr_t)uc_priv->fb,
				(uintptr_t)uc_priv->fb + uc_priv->fb_size);
			save_buf = uc_priv->fb;
			save_size = uc_priv->fb_size;
			print_info(w, h, fb_fmt, save_size);
			ret = save_to_sd(save_buf, save_size);
			goto cleanup;
		}
	}

	if (!g_fallback_buf) {
		pr_err("No output buffer available\n");
		return CMD_RET_FAILURE;
	}
	invalidate_dcache_range((uintptr_t)g_fallback_buf,
				(uintptr_t)g_fallback_buf + g_fallback_size);
	print_info(w, h, "ARGB8888", g_fallback_size);
	ret = save_to_sd(g_fallback_buf, g_fallback_size);

cleanup:

	if (g_fallback_buf) {
		free(g_fallback_buf);
		g_fallback_buf = NULL;
		g_fallback_size = 0;
	}

	return ret;
}

U_BOOT_CMD(
	pic_test, 3, 0, do_pic_test,
	"Decode PNG and save to SD card",
	"<addr> <size>"
);
