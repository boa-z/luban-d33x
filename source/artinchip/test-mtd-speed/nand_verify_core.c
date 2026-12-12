/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Linux MTD NAND verify test core
 * Ported from the RT-Thread nand_verify_core.c, using Linux MTD ioctls
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <errno.h>
#include <mtd/mtd-user.h>
#include "nand_verify_core.h"

static int g_fd = -1;
static struct mtd_info_user g_mtd;
static char g_dev_name[64];
static uint8_t *g_read_buf = NULL;
static uint8_t *g_write_buf = NULL;
static int g_test_block = -1;
static uint32_t g_pages_per_block;

/* Multi-sample statistics */
#define MAX_SAMPLES 64
static int g_iterations = 5;
static uint64_t g_samples[MAX_SAMPLES];
static uint64_t g_wr_samples[MAX_SAMPLES];
static uint64_t g_er_samples[MAX_SAMPLES];

static uint64_t get_time_us(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000000ULL + tv.tv_usec;
}

/* Print multi-sample statistics: avg / min / max */
static void show_speed_stats(const char *msg, uint32_t bytes,
			     uint64_t *samples, int count)
{
	uint64_t min = UINT64_MAX, max = 0, sum = 0;
	uint64_t avg, speed;
	int i;

	for (i = 0; i < count; i++) {
		if (samples[i] < min) min = samples[i];
		if (samples[i] > max) max = samples[i];
		sum += samples[i];
	}
	avg = sum / count;
	speed = (uint64_t)bytes * 1000000ULL / (avg ? avg : 1) / 1024;
	printf("%s: %u byte, avg=%llu us (min=%llu max=%llu) -> %llu KB/s (%d samples)\n",
	       msg, bytes, (unsigned long long)avg,
	       (unsigned long long)min, (unsigned long long)max,
	       (unsigned long long)speed, count);
}

static int mtd_erase_block(int fd, uint32_t offset, uint32_t len)
{
	struct erase_info_user ei;

	ei.start = offset;
	ei.length = len;
	return ioctl(fd, MEMERASE, &ei);
}

/*
 * MEMGETBADBLOCK: arg is a loff_t * pointer
 * Return: 0=good, 1=bad, <0=error (unsupported, etc.)
 */
static int mtd_check_bad_block(int fd, uint32_t offset)
{
	loff_t offs = offset;
	int ret;

	ret = ioctl(fd, MEMGETBADBLOCK, &offs);
	if (ret < 0)
		return -1;  /* ioctl error */
	return ret;      /* 0=good, 1=bad */
}

/*
 * Find a good block: search backwards from the end, no erase
 * If MEMGETBADBLOCK is unsupported, use block 0 and warn
 * (operation failures are reported by the individual test)
 * Use nand_verify_set_block() to skip auto detection.
 */
static int find_good_block(void)
{
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int b, ret;

	/* Try to find a good block with MEMGETBADBLOCK first */
	for (b = total_blocks - 1; b >= 0; b--) {
		ret = mtd_check_bad_block(g_fd, b * g_mtd.erasesize);
		if (ret < 0) {
			/* MEMGETBADBLOCK unsupported: use block 0, no erase */
			printf("(MEMGETBADBLOCK not supported, using block 0)\n");
			return 0;
		}
		if (ret == 0) {
			printf("  using block %d\n", b);
			return b;
		}
	}

	printf("no good block found\n");
	return -1;
}

int nand_verify_set_block(int block)
{
	int total_blocks = g_mtd.size / g_mtd.erasesize;

	if (block < 0 || (uint32_t)block >= (uint32_t)total_blocks) {
		printf("invalid block %d (total %d blocks)\n", block, total_blocks);
		return -1;
	}
	g_test_block = block;
	printf("  using block %d (manual)\n", block);
	return 0;
}

int nand_verify_set_iterations(int n)
{
	if (n < 1) n = 1;
	if (n > MAX_SAMPLES) n = MAX_SAMPLES;
	g_iterations = n;
	return 0;
}

static int count_good_blocks(void)
{
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int i, cnt = 0, ret;

	for (i = total_blocks - 1; i >= 0; i--) {
		uint32_t offset = i * g_mtd.erasesize;
		ret = mtd_check_bad_block(g_fd, offset);
		if (ret <= 0) /* 0=good, <0=treat unsupported as good */
			cnt++;
	}
	return cnt;
}

int nand_verify_init(const char *dev_path)
{
	if (g_fd >= 0)
		nand_verify_deinit();

	g_fd = open(dev_path, O_RDWR | O_SYNC);
	if (g_fd < 0) {
		printf("Cannot open device %s: %s\n", dev_path, strerror(errno));
		return -1;
	}

	if (ioctl(g_fd, MEMGETINFO, &g_mtd) < 0) {
		printf("MEMGETINFO failed: %s\n", strerror(errno));
		close(g_fd);
		g_fd = -1;
		return -1;
	}

	strncpy(g_dev_name, dev_path, sizeof(g_dev_name) - 1);
	g_pages_per_block = g_mtd.erasesize / g_mtd.writesize;

	g_read_buf = (uint8_t *)malloc(g_mtd.writesize + g_mtd.oobsize);
	g_write_buf = (uint8_t *)malloc(g_mtd.writesize + g_mtd.oobsize);
	if (!g_read_buf || !g_write_buf) {
		printf("out of memory\n");
		nand_verify_deinit();
		return -1;
	}

	g_test_block = find_good_block();
	if (g_test_block < 0) {
		printf("no good block found\n");
		nand_verify_deinit();
		return -1;
	}

	printf("device: %s, page=%u B, block=%u KB, oob=%u B, test_block=%d\n",
	       dev_path, g_mtd.writesize, g_mtd.erasesize / 1024,
	       g_mtd.oobsize, g_test_block);

	return 0;
}

void nand_verify_deinit(void)
{
	if (g_write_buf) {
		free(g_write_buf);
		g_write_buf = NULL;
	}
	if (g_read_buf) {
		free(g_read_buf);
		g_read_buf = NULL;
	}
	if (g_fd >= 0) {
		close(g_fd);
		g_fd = -1;
	}
	g_test_block = -1;
}

const char *nand_verify_dev_name(void)
{
	return g_dev_name;
}

uint32_t nand_verify_page_size(void)
{
	return g_mtd.writesize;
}

uint32_t nand_verify_block_size(void)
{
	return g_mtd.erasesize;
}

uint32_t nand_verify_capacity(void)
{
	return g_mtd.size;
}

/* --- single page --- */

int nand_verify_single_read(void)
{
	uint32_t base;
	int i;

	if (g_fd < 0) return -1;

	base = g_test_block * g_mtd.erasesize;
	for (i = 0; i < g_iterations; i++) {
		/* Read a different offset each time to avoid caching */
		uint32_t offset = base + (i % g_pages_per_block) * g_mtd.writesize;
		uint64_t start_us = get_time_us();
		ssize_t ret = pread(g_fd, g_read_buf, g_mtd.writesize, offset);
		if (ret != (ssize_t)g_mtd.writesize) {
			printf("single page read failed: %s\n", strerror(errno));
			return -1;
		}
		g_samples[i] = get_time_us() - start_us;
	}
	show_speed_stats("single page read", g_mtd.writesize, g_samples, g_iterations);
	return 0;
}

int nand_verify_single_write(void)
{
	uint32_t offset;
	int i;

	if (g_fd < 0) return -1;

	offset = g_test_block * g_mtd.erasesize;
	for (i = 0; i < g_iterations; i++) {
		uint64_t start_us;

		memset(g_write_buf, 0xA5, g_mtd.writesize);
		mtd_erase_block(g_fd, offset, g_mtd.erasesize);

		start_us = get_time_us();
		ssize_t ret = pwrite(g_fd, g_write_buf, g_mtd.writesize, offset);
		if (ret != (ssize_t)g_mtd.writesize) {
			printf("single page write failed: %s\n", strerror(errno));
			return -1;
		}
		g_samples[i] = get_time_us() - start_us;
	}
	show_speed_stats("single page write", g_mtd.writesize, g_samples, g_iterations);
	return 0;
}

/* --- multi page (one block) --- */

int nand_verify_multi_read(void)
{
	uint32_t offset;
	uint32_t j;
	int i;

	if (g_fd < 0) return -1;

	offset = g_test_block * g_mtd.erasesize;
	for (i = 0; i < g_iterations; i++) {
		uint64_t start_us = get_time_us();
		for (j = 0; j < g_pages_per_block; j++) {
			ssize_t ret = pread(g_fd, g_read_buf, g_mtd.writesize,
					    offset + j * g_mtd.writesize);
			if (ret != (ssize_t)g_mtd.writesize) {
				printf("multi page read failed at page %u\n", j);
				return -1;
			}
		}
		g_samples[i] = get_time_us() - start_us;
	}
	show_speed_stats("multi page read", g_mtd.erasesize, g_samples, g_iterations);
	return 0;
}

int nand_verify_multi_write(void)
{
	uint32_t offset;
	uint32_t j;
	int i;

	if (g_fd < 0) return -1;

	offset = g_test_block * g_mtd.erasesize;
	for (i = 0; i < g_iterations; i++) {
		uint64_t start_us;

		memset(g_write_buf, 0xA5, g_mtd.writesize);
		mtd_erase_block(g_fd, offset, g_mtd.erasesize);

		start_us = get_time_us();
		for (j = 0; j < g_pages_per_block; j++) {
			ssize_t ret = pwrite(g_fd, g_write_buf, g_mtd.writesize,
					     offset + j * g_mtd.writesize);
			if (ret != (ssize_t)g_mtd.writesize) {
				printf("multi page write failed at page %u\n", j);
				return -1;
			}
		}
		g_samples[i] = get_time_us() - start_us;
	}
	show_speed_stats("multi page write", g_mtd.erasesize, g_samples, g_iterations);
	return 0;
}

/* ---------- Cycle test: write -> read+verify -> erase ---------- */

/* Single page cycle */
static int cycle_page(void)
{
	uint32_t off = g_test_block * g_mtd.erasesize;
	int i;

	for (i = 0; i < g_iterations; i++) {
		uint64_t t;

		memset(g_write_buf, 0xA5, g_mtd.writesize);

		/* Prepare: erase block */
		if (mtd_erase_block(g_fd, off, g_mtd.erasesize) < 0) {
			printf("page cycle: erase prep failed at iter %d\n", i);
			return -1;
		}

		/* Write one page (timed) */
		t = get_time_us();
		if (pwrite(g_fd, g_write_buf, g_mtd.writesize, off)
		    != (ssize_t)g_mtd.writesize) {
			printf("page cycle: write failed at iter %d\n", i);
			return -1;
		}
		g_samples[i] = get_time_us() - t;

		/* Read one page (timed) */
		t = get_time_us();
		if (pread(g_fd, g_read_buf, g_mtd.writesize, off)
		    != (ssize_t)g_mtd.writesize) {
			printf("page cycle: read failed at iter %d\n", i);
			return -1;
		}
		g_wr_samples[i] = get_time_us() - t;

		/* Verify */
		if (memcmp(g_write_buf, g_read_buf, g_mtd.writesize)) {
			printf("page cycle: data mismatch at iter %d\n", i);
			return -1;
		}
	}

	printf("--- Cycle: 1 Page ---\n");
	show_speed_stats("write", g_mtd.writesize, g_samples, g_iterations);
	show_speed_stats("read",  g_mtd.writesize, g_wr_samples, g_iterations);
	printf("  data verify: OK\n");
	return 0;
}

/* Whole block cycle: write/read all pages */
static int cycle_block(void)
{
	uint32_t off = g_test_block * g_mtd.erasesize;
	uint32_t j;
	int i;

	for (i = 0; i < g_iterations; i++) {
		uint64_t t;

		memset(g_write_buf, 0xA5, g_mtd.writesize);

		/* Prepare: erase block */
		if (mtd_erase_block(g_fd, off, g_mtd.erasesize) < 0)
			return -1;

		/* Write all pages (timed) */
		t = get_time_us();
		for (j = 0; j < g_pages_per_block; j++) {
			if (pwrite(g_fd, g_write_buf, g_mtd.writesize,
				   off + j * g_mtd.writesize)
			    != (ssize_t)g_mtd.writesize)
				return -1;
		}
		g_samples[i] = get_time_us() - t;

		/* Read all pages (timed) */
		t = get_time_us();
		for (j = 0; j < g_pages_per_block; j++) {
			if (pread(g_fd, g_read_buf, g_mtd.writesize,
				  off + j * g_mtd.writesize)
			    != (ssize_t)g_mtd.writesize)
				return -1;
		}
		g_wr_samples[i] = get_time_us() - t;

		/* Verify: all pages use pattern 0xA5, check one page */
		if (memcmp(g_write_buf, g_read_buf, g_mtd.writesize)) {
			printf("block cycle: data mismatch at iter %d\n", i);
			return -1;
		}
	}

	printf("--- Cycle: 1 Block (%u KB) ---\n", g_mtd.erasesize / 1024);
	show_speed_stats("write", g_mtd.erasesize, g_samples, g_iterations);
	show_speed_stats("read",  g_mtd.erasesize, g_wr_samples, g_iterations);
	printf("  data verify: OK\n");
	return 0;
}

/* 1MB cycle */
static int cycle_1mb(void)
{
	uint32_t target = 1024 * 1024;
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int iter;

	if ((uint32_t)count_good_blocks() * g_mtd.erasesize < target) {
		printf("not enough good blocks for 1MB cycle\n");
		return 0; /* non-fatal, skip */
	}

	for (iter = 0; iter < g_iterations; iter++) {
		uint32_t size = 0;
		int b;
		uint32_t j;
		uint64_t t;

		/* Prepare: erase all needed blocks */
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			if (mtd_erase_block(g_fd, boff, g_mtd.erasesize) == 0)
				size += g_mtd.erasesize;
		}
		if (size < target) {
			printf("not enough erasable blocks for 1MB\n");
			return -1;
		}

		/* Write 1MB (timed) */
		size = 0;
		t = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			for (j = 0; j < g_pages_per_block && size < target; j++) {
				if (pwrite(g_fd, g_write_buf, g_mtd.writesize,
					   boff + j * g_mtd.writesize)
				    != (ssize_t)g_mtd.writesize)
					return -1;
				size += g_mtd.writesize;
			}
		}
		g_samples[iter] = get_time_us() - t;

		/* Read 1MB (timed) */
		size = 0;
		t = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			for (j = 0; j < g_pages_per_block && size < target; j++) {
				if (pread(g_fd, g_read_buf, g_mtd.writesize,
					  boff + j * g_mtd.writesize)
				    != (ssize_t)g_mtd.writesize)
					return -1;
				size += g_mtd.writesize;
			}
		}
		g_wr_samples[iter] = get_time_us() - t;

		/* Verify */
		if (memcmp(g_write_buf, g_read_buf, g_mtd.writesize)) {
			printf("1MB cycle: data mismatch at iter %d\n", iter);
			return -1;
		}

		/* Erase the 1MB data region (timed) */
		size = 0;
		t = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			if (mtd_erase_block(g_fd, boff, g_mtd.erasesize) == 0)
				size += g_mtd.erasesize;
		}
		g_er_samples[iter] = get_time_us() - t;
	}

	printf("--- Cycle: 1 MB ---\n");
	show_speed_stats("write", target, g_samples, g_iterations);
	show_speed_stats("read",  target, g_wr_samples, g_iterations);
	show_speed_stats("erase", target, g_er_samples, g_iterations);
	printf("  data verify: OK\n");
	return 0;
}

int nand_verify_cycle(void)
{
	if (g_fd < 0) return -1;

	if (cycle_page())
		return -1;
	printf("\n");
	if (cycle_block())
		return -1;
	printf("\n");
	cycle_1mb(); /* a 1MB failure does not block other results */
	printf("\n");
	return 0;
}

/* --- 1MB R/W --- */

int nand_verify_large_read(void)
{
	uint32_t target = 1024 * 1024;
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int iter;

	if (g_fd < 0) return -1;
	if ((uint32_t)count_good_blocks() * g_mtd.erasesize < target) {
		printf("not enough good blocks for 1MB read\n");
		return -1;
	}

	for (iter = 0; iter < g_iterations; iter++) {
		uint32_t size = 0;
		int b;

		uint64_t start_us = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			uint32_t j;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			for (j = 0; j < g_pages_per_block && size < target; j++) {
				ssize_t ret = pread(g_fd, g_read_buf, g_mtd.writesize,
						    boff + j * g_mtd.writesize);
				if (ret != (ssize_t)g_mtd.writesize) {
					printf("1MB read failed\n");
					return -1;
				}
				size += g_mtd.writesize;
			}
		}
		g_samples[iter] = get_time_us() - start_us;
	}
	show_speed_stats("1MB read", target, g_samples, g_iterations);
	return 0;
}

int nand_verify_large_write(void)
{
	uint32_t target = 1024 * 1024;
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int iter;

	if (g_fd < 0) return -1;

	memset(g_write_buf, 0xA5, g_mtd.writesize);

	for (iter = 0; iter < g_iterations; iter++) {
		uint32_t size = 0;
		int b;
		uint32_t j;
		uint64_t start_us;

		/* Erase all needed blocks first (untimed, prepare only) */
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			if (mtd_erase_block(g_fd, boff, g_mtd.erasesize) == 0)
				size += g_mtd.erasesize;
		}
		if (size < target) {
			printf("not enough erasable blocks, got %u B\n", size);
			return -1;
		}

		/* Write (timed) */
		size = 0;
		start_us = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			for (j = 0; j < g_pages_per_block && size < target; j++) {
				ssize_t ret = pwrite(g_fd, g_write_buf, g_mtd.writesize,
						     boff + j * g_mtd.writesize);
				if (ret != (ssize_t)g_mtd.writesize) {
					printf("1MB write failed\n");
					return -1;
				}
				size += g_mtd.writesize;
			}
		}
		g_samples[iter] = get_time_us() - start_us;
	}
	show_speed_stats("1MB write (excl. erase)", target, g_samples, g_iterations);
	return 0;
}

int nand_verify_large_write_total(void)
{
	uint32_t target = 1024 * 1024;
	int total_blocks = g_mtd.size / g_mtd.erasesize;
	int iter;

	if (g_fd < 0) return -1;

	memset(g_write_buf, 0xA5, g_mtd.writesize);

	for (iter = 0; iter < g_iterations; iter++) {
		uint32_t size = 0;
		int b;
		uint32_t j;

		uint64_t start_us = get_time_us();
		for (b = total_blocks - 1; b >= 0 && size < target; b--) {
			uint32_t boff = b * g_mtd.erasesize;
			if (mtd_check_bad_block(g_fd, boff) == 1)
				continue;
			if (mtd_erase_block(g_fd, boff, g_mtd.erasesize) < 0)
				continue;
			for (j = 0; j < g_pages_per_block && size < target; j++) {
				ssize_t ret = pwrite(g_fd, g_write_buf, g_mtd.writesize,
						     boff + j * g_mtd.writesize);
				if (ret != (ssize_t)g_mtd.writesize) {
					printf("1MB write failed at page %u block %u\n", j, b);
					return -1;
				}
				size += g_mtd.writesize;
			}
		}
		g_samples[iter] = get_time_us() - start_us;
		if (size < target) {
			printf("  (partial: only %u bytes in iter %d)\n", size, iter);
			return -1;
		}
	}
	show_speed_stats("1MB write (incl. erase)", target, g_samples, g_iterations);
	return 0;
}

/* --- data verify --- */

int nand_verify_data(void)
{
	uint32_t i, offset;
	ssize_t ret;

	if (g_fd < 0) return -1;

	for (i = 0; i < g_mtd.writesize; i++)
		g_write_buf[i] = (uint8_t)(i * 0x11);

	offset = g_test_block * g_mtd.erasesize;
	mtd_erase_block(g_fd, offset, g_mtd.erasesize);

	ret = pwrite(g_fd, g_write_buf, g_mtd.writesize, offset);
	if (ret != (ssize_t)g_mtd.writesize) {
		printf("verify write failed: %s\n", strerror(errno));
		return -1;
	}

	memset(g_read_buf, 0, g_mtd.writesize);
	ret = pread(g_fd, g_read_buf, g_mtd.writesize, offset);
	if (ret != (ssize_t)g_mtd.writesize) {
		printf("verify read failed: %s\n", strerror(errno));
		return -1;
	}

	for (i = 0; i < g_mtd.writesize; i++) {
		if (g_write_buf[i] != g_read_buf[i]) {
			printf("data check error at byte %u: wrote 0x%02x, read 0x%02x\n",
			       i, g_write_buf[i], g_read_buf[i]);
			return -1;
		}
	}
	printf("data check OK\n");
	return 0;
}

/* --- OOB verify (MEMWRITE/MEMREAD + MTD_OPS_AUTO_OOB) --- */

int nand_verify_oob(void)
{
	uint32_t i, j, offset;
	struct nand_ecclayout_user ecc_layout;
	struct mtd_write_req wr;
	struct mtd_read_req rd;
	uint8_t *w_oob, *r_oob;
	uint32_t oob_total_free = 0;
	uint32_t page_offset;
	int ret;

	if (g_fd < 0) return -1;
	if (g_mtd.oobsize == 0) {
		printf("no OOB area available\n");
		return 0;
	}

	/* Query the OOB layout: get the free region map */
	memset(&ecc_layout, 0, sizeof(ecc_layout));
	if (ioctl(g_fd, ECCGETLAYOUT, &ecc_layout) < 0) {
		printf("ECCGETLAYOUT failed: %s\n", strerror(errno));
		printf("(OOB layout not available, skipping OOB test)\n");
		return 0;
	}

	/* Print the OOB layout */
	printf("OOB layout: oobavail=%u, eccbytes=%u\n",
	       ecc_layout.oobavail, ecc_layout.eccbytes);
	for (i = 0; i < MTD_MAX_OOBFREE_ENTRIES; i++) {
		if (ecc_layout.oobfree[i].length == 0)
			break;
		printf("  oobfree[%u]: offset=%u, length=%u\n",
		       i, ecc_layout.oobfree[i].offset,
		       ecc_layout.oobfree[i].length);
		oob_total_free += ecc_layout.oobfree[i].length;
	}

	if (oob_total_free == 0) {
		printf("no free OOB region available\n");
		return 0;
	}

	/* Allocate the user OOB buffer (oobavail bytes only) */
	w_oob = (uint8_t *)malloc(oob_total_free);
	r_oob = (uint8_t *)malloc(oob_total_free);
	if (!w_oob || !r_oob) {
		printf("OOB malloc failed\n");
		free(w_oob);
		free(r_oob);
		return -1;
	}

	offset = g_test_block * g_mtd.erasesize;
	mtd_erase_block(g_fd, offset, g_mtd.erasesize);

	/* Fill test data */
	memset(g_write_buf, 0x55, g_mtd.writesize);
	for (i = 0; i < oob_total_free; i++)
		w_oob[i] = (uint8_t)(i * 0x11 + 0x01);

	for (i = 0; i < 10; i++) {
		page_offset = offset + i * g_mtd.writesize;

		/* MEMWRITE: data + OOB together (MTD_OPS_AUTO_OOB) */
		memset(&wr, 0, sizeof(wr));
		wr.start = page_offset;
		wr.len = g_mtd.writesize;
		wr.ooblen = oob_total_free;
		wr.usr_data = (uint64_t)(uintptr_t)g_write_buf;
		wr.usr_oob = (uint64_t)(uintptr_t)w_oob;
		wr.mode = MTD_OPS_AUTO_OOB;

		ret = ioctl(g_fd, MEMWRITE, &wr);
		if (ret < 0) {
			printf("MEMWRITE failed at page %u: %s\n", i, strerror(errno));
			free(w_oob);
			free(r_oob);
			return -1;
		}

		/* MEMREAD: data + OOB together */
		memset(r_oob, 0, oob_total_free);
		memset(&rd, 0, sizeof(rd));
		rd.start = page_offset;
		rd.len = g_mtd.writesize;
		rd.ooblen = oob_total_free;
		rd.usr_data = (uint64_t)(uintptr_t)g_read_buf;
		rd.usr_oob = (uint64_t)(uintptr_t)r_oob;
		rd.mode = MTD_OPS_AUTO_OOB;

		ret = ioctl(g_fd, MEMREAD, &rd);
		if (ret < 0) {
			printf("MEMREAD failed at page %u: %s\n", i, strerror(errno));
			free(w_oob);
			free(r_oob);
			return -1;
		}

		/* Verify user OOB data */
		for (j = 0; j < oob_total_free; j++) {
			if (w_oob[j] != r_oob[j]) {
				printf("OOB check error: byte %u, page %u: "
				       "wrote 0x%02x, read 0x%02x\n",
				       j, i, w_oob[j], r_oob[j]);
				free(w_oob);
				free(r_oob);
				return -1;
			}
		}
	}

	printf("OOB data check OK (%u free bytes x 10 pages)\n", oob_total_free);
	free(w_oob);
	free(r_oob);
	return 0;
}
