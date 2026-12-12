// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (c) 2013 Google, Inc
 *
 * (C) Copyright 2012
 * Pavel Herrmann <morpheus.ibis@gmail.com>
 */

#include <common.h>
#include <command.h>
#include <mapmem.h>
#include <malloc.h>
#include <memalign.h>
#include <time.h>
#include <asm/cache.h>
#include <asm/io.h>
#include <dma.h>

static int do_dma_m2m(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	int ret, len;
	unsigned long src, dst;

	src = simple_strtoul(argv[0], NULL, 16);
	dst = simple_strtoul(argv[1], NULL, 16);
	len = simple_strtoul(argv[2], NULL, 16);

	ret = dma_memcpy((void *)dst, (void *)src, len);
	return ret;
}

/* Fill, DMA copy and byte-by-byte verify */
static int do_dma_test(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	u32 len, loop = 1, alloc_len, i, j, errors = 0;
	u8 *src = NULL, *dst = NULL;
	unsigned long t0, t1;

	len = simple_strtoul(argv[0], NULL, 16);
	if (argc >= 2)
		loop = simple_strtoul(argv[1], NULL, 16);

	if (!len || !loop) {
		printf("dma test: invalid len(%#x) or loop(%d)\n", len, loop);
		return CMD_RET_USAGE;
	}

	alloc_len = roundup(len, ARCH_DMA_MINALIGN);
	src = malloc_cache_aligned(alloc_len);
	dst = malloc_cache_aligned(alloc_len);
	if (!src || !dst) {
		printf("dma test: malloc failed\n");
		goto out_err;
	}

	for (j = 0; j < loop; j++) {
		for (i = 0; i < alloc_len; i++)
			src[i] = (u8)((i * 0x15 + 0x11) & 0xff);

		t0 = timer_get_us();
		if (dma_memcpy(dst, src, len) < 0) {
			printf("dma test: dma_memcpy failed\n");
			goto out_err;
		}
		t1 = timer_get_us();

		for (i = 0; i < len; i++) {
			if (dst[i] != src[i]) {
				printf("dma test: FAIL @%#x: %02x != %02x\n",
					i, dst[i], src[i]);
				errors = 1;
				break;
			}
		}

		if (errors)
			goto out_err;
		printf("dma test: loop %d/%d PASS (%lu us)\n", j + 1, loop,
		       t1 - t0);
	}

	printf("dma test: PASS (len %#x, %d loops)\n", len, loop);
	free(src);
	free(dst);
	return 0;

out_err:
	if (src)
		free(src);
	if (dst)
		free(dst);
	return CMD_RET_FAILURE;
}

static struct cmd_tbl dma_commands[] = {
	U_BOOT_CMD_MKENT(m2m, 3, 1, do_dma_m2m, "m2m src dst len", ""),
	U_BOOT_CMD_MKENT(test, 2, 1, do_dma_test, "test len [loop]", ""),
};

static int do_dma(struct cmd_tbl *cmdtp, int flag, int argc, char * const argv[])
{
	struct cmd_tbl *sub_cmd;
	int ret;

	if (argc < 2)
		return CMD_RET_USAGE;
	sub_cmd = find_cmd_tbl(argv[1], dma_commands, ARRAY_SIZE(dma_commands));
	argc -= 2;
	argv += 2;

	if ((!sub_cmd || argc > sub_cmd->maxargs) ||
	    ((sub_cmd->name[0] != 'm') && (argc < 1)))
		return CMD_RET_USAGE;

	ret = sub_cmd->cmd(sub_cmd, flag, argc, argv);

	return cmd_process_error(sub_cmd, ret);
}

U_BOOT_CMD(
	dma,   6,      1,      do_dma,
	"DMA operations",
	"m2m src dst len       Memory to Memory DMA copy\n"
	"test len [loop]       DMA copy test with pattern verify"
);
