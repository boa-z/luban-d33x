/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: dma-buf CPU/DMA coherency test
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <getopt.h>

#include "mpp_ge.h"
#include "dma_allocator.h"
#include "mpp_time.h"

#define DEF_WIDTH		256
#define DEF_HEIGHT		128
#define DEF_LOOPS		1000000000

/* how often print_state() reports the running counters */
#define STATE_INTERVAL_MS	(30 * 1000)

#define MAX_REPORT		8	/* max mismatches printed per test */

#define FILL_COLOR		0xff123456	/* test1: the constant GE writes */
#define CPU_STALE_COLOR		0xa5a5a5a5	/* test1: CPU priming value */
#define DST_STALE_COLOR		0x5a5a5a5a	/* test2: dst priming value */

static struct {
	int width;
	int height;
	int loops;
	int no_sync;		/* -n: no cache maintenance at all */
	int range_sync;		/* -r: use the SDK's dmabuf_sync_range() */
	int verbose;		/* -v: print every sync */
} g_opt = {
	.width = DEF_WIDTH,
	.height = DEF_HEIGHT,
	.loops = DEF_LOOPS,
	.range_sync = 1,
};

/* Verbose output, gated on -v. */
#define vlog(fmt, arg...) do { \
	if (g_opt.verbose) \
		printf(fmt, ##arg); \
} while (0)

struct dmabuf {
	int fd;
	int width;
	int height;
	unsigned int stride;		/* bytes */
	unsigned long len;		/* stride * height */
	unsigned int *pix;		/* u32 view of the mapping */
	struct mpp_buf buf;		/* descriptor handed to the GE */
};

struct test_stat {
	int fail;	/* loops that reported bad pixels or a setup error */
	int err;	/* subset of those where the setup itself failed */
};

enum sync_op {
	SYNC_CLEAN,		/* clean / writeback, CPU -> DMA */
	SYNC_INVALID,		/* invalidate, DMA -> CPU */
};

static unsigned int g_pattern_salt;

/* every pixel differs, so a mismatch can be located from its coordinates */
static unsigned int pattern_at(int x, int y)
{
	return 0x5eed0000u ^ ((unsigned int)x * 0x9e3779b1u) ^
	       ((unsigned int)y * 0x85ebca6bu) ^ g_pattern_salt;
}

static unsigned int align_up(unsigned int v, unsigned int a)
{
	return (v + a - 1) & ~(a - 1);
}

static void print_help(const char *prog)
{
	printf("Usage: %s [options]:\n"
	       "\t-w <width>     buffer width  (default %d)\n"
	       "\t-g <height>    buffer height (default %d)\n"
	       "\t-c <count>     run the tests <count> times (default %d)\n"
	       "\t-n             do NOT sync at all (negative control)\n"
	       "\t-r <0|1>       sync via dmabuf_sync_range() (1, default) or dmabuf_sync() (0)\n"
	       "\t-v             verbose: print every sync\n"
	       "\t-h             help\n\n"
	       "Example: %s -w 1920 -g 1080 -c 3\n",
	       prog, DEF_WIDTH, DEF_HEIGHT, DEF_LOOPS, prog);
}

static int buf_alloc(int heap_fd, struct dmabuf *b)
{
	memset(b, 0, sizeof(*b));
	b->fd = -1;
	b->width = g_opt.width;
	b->height = g_opt.height;
	/* ARGB8888: keep step with the GE's ge_cal_stride(), stride aligned to 8 */
	b->stride = align_up((unsigned int)b->width * 4, 8);
	b->len = (unsigned long)b->stride * b->height;

	b->fd = dmabuf_alloc(heap_fd, (int)b->len);
	if (b->fd < 0) {
		printf("[fail] dmabuf_alloc(%lu bytes) failed\n", b->len);
		return -1;
	}

	b->pix = (unsigned int *)dmabuf_mmap(b->fd, (int)b->len);
	if (!b->pix) {
		printf("[fail] mmap %lu bytes failed\n", b->len);
		dmabuf_free(b->fd);
		b->fd = -1;
		return -1;
	}

	b->buf.buf_type = MPP_DMA_BUF_FD;
	b->buf.fd[0] = b->fd;
	b->buf.stride[0] = b->stride;
	b->buf.size.width = b->width;
	b->buf.size.height = b->height;
	b->buf.format = MPP_FMT_ARGB_8888;

	vlog("  alloc: %dx%d ARGB8888 stride %u len %lu fd %d\n",
	     b->width, b->height, b->stride, b->len, b->fd);
	return 0;
}

static void buf_free(struct dmabuf *b)
{
	if (b->pix) {
		dmabuf_munmap((unsigned char *)b->pix, (int)b->len);
		b->pix = NULL;
	}
	if (b->fd >= 0) {
		dmabuf_free(b->fd);
		b->fd = -1;
	}
}

static int buf_sync(struct dmabuf *b, enum sync_op op, const char *why)
{
	int flag = (op == SYNC_CLEAN) ? CACHE_CLEAN : CACHE_INVALID;
	int ret;

	if (g_opt.no_sync)
		return 0;

	if (g_opt.range_sync)
		ret = dmabuf_sync_range(b->fd, (unsigned char *)b->pix,
					(int)b->len, flag);
	else
		ret = dmabuf_sync(b->fd, flag);

	if (ret < 0) {
		printf("[fail] %s %s on fd %d failed: %s\n",
		       g_opt.range_sync ? "SYNC_RANGE" : "SYNC", why,
		       b->fd, strerror(errno));
		return -1;
	}
	vlog("  sync(%s): %s\n", g_opt.range_sync ? "range" : "ioctl", why);
	return 0;
}

static void fill_stale(struct dmabuf *b, unsigned int color)
{
	int x, y;

	for (y = 0; y < b->height; y++) {
		unsigned int *row = b->pix + (unsigned long)y * (b->stride / 4);

		for (x = 0; x < b->width; x++)
			row[x] = color;
	}
}

static void fill_pattern(struct dmabuf *b)
{
	int x, y;

	for (y = 0; y < b->height; y++) {
		unsigned int *row = b->pix + (unsigned long)y * (b->stride / 4);

		for (x = 0; x < b->width; x++)
			row[x] = pattern_at(x, y);
	}
}

/*
 * Pixel by pixel check. Returns the number of bad pixels.  expect is ignored
 * when expect_from_pattern is set, so callers use verify_color() or
 * verify_pattern() rather than passing a value that is never looked at.
 */
static int verify_pixels(struct dmabuf *b, unsigned int expect,
			 int expect_from_pattern, const char *tag)
{
	int bad = 0, shown = 0;
	int x, y;

	for (y = 0; y < b->height; y++) {
		unsigned int *row = b->pix + (unsigned long)y * (b->stride / 4);

		for (x = 0; x < b->width; x++) {
			unsigned int want = expect_from_pattern ?
					    pattern_at(x, y) : expect;

			if (row[x] == want)
				continue;
			bad++;
			if (shown++ < MAX_REPORT)
				printf("[%s] (%4d,%4d) idx%7d expect 0x%08x got 0x%08x\n",
				       tag, x, y, y * (int)(b->stride / 4) + x,
				       want, row[x]);
		}
	}

	if (bad)
		printf("[%s] %d / %d pixels MISMATCH\n",
		       tag, bad, b->width * b->height);
	else
		vlog("  [%s] all %d pixels match\n", tag, b->width * b->height);

	return bad;
}

/* Every pixel should hold the constant colour the GE was told to write. */
static int verify_color(struct dmabuf *b, unsigned int expect, const char *tag)
{
	return verify_pixels(b, expect, 0, tag);
}

/* Every pixel should hold the per-pixel pattern the buffer was filled with. */
static int verify_pattern(struct dmabuf *b, const char *tag)
{
	return verify_pixels(b, 0, 1, tag);
}

static int ge_run_fill(struct mpp_ge *ge, struct ge_fillrect *fill)
{
	int added, ret;

	added = (mpp_ge_add_dmabuf(ge, fill->dst_buf.fd[0]) == 0);
	if (!added)
		printf("[fail] mpp_ge_add_dmabuf(fd %d) failed\n",
		       fill->dst_buf.fd[0]);

	ret = mpp_ge_fillrect(ge, fill);
	if (ret < 0) {
		printf("[fail] mpp_ge_fillrect failed: %d\n", ret);
		goto out;
	}
	ret = mpp_ge_emit(ge);
	if (ret < 0) {
		printf("[fail] mpp_ge_emit failed: %d\n", ret);
		goto out;
	}
	ret = mpp_ge_sync(ge);
	if (ret < 0) {
		printf("[fail] mpp_ge_sync failed: %d\n", ret);
		goto out;
	}
	ret = 0;
out:
	/* rm must mirror add: removing a fd that was never added fails */
	if (added)
		mpp_ge_rm_dmabuf(ge, fill->dst_buf.fd[0]);
	return ret;
}

static int ge_run_bitblt(struct mpp_ge *ge, struct ge_bitblt *blt)
{
	int src_added, dst_added, ret;

	src_added = (mpp_ge_add_dmabuf(ge, blt->src_buf.fd[0]) == 0);
	dst_added = (mpp_ge_add_dmabuf(ge, blt->dst_buf.fd[0]) == 0);
	if (!src_added || !dst_added)
		printf("[fail] mpp_ge_add_dmabuf(src %d / dst %d) failed\n",
		       blt->src_buf.fd[0], blt->dst_buf.fd[0]);

	ret = mpp_ge_bitblt(ge, blt);
	if (ret < 0) {
		printf("[fail] mpp_ge_bitblt failed: %d\n", ret);
		goto out;
	}
	ret = mpp_ge_emit(ge);
	if (ret < 0) {
		printf("[fail] mpp_ge_emit failed: %d\n", ret);
		goto out;
	}
	ret = mpp_ge_sync(ge);
	if (ret < 0) {
		printf("[fail] mpp_ge_sync failed: %d\n", ret);
		goto out;
	}
	ret = 0;
out:
	if (dst_added)
		mpp_ge_rm_dmabuf(ge, blt->dst_buf.fd[0]);
	if (src_added)
		mpp_ge_rm_dmabuf(ge, blt->src_buf.fd[0]);
	return ret;
}

static int test_dma_to_cpu(struct mpp_ge *ge, struct dmabuf *b)
{
	struct ge_fillrect fill;
	int bad;

	vlog("\n--- test1: DMA(GE) write -> CPU read ---\n");

	vlog("  CPU primes with stale 0x%08x and writes it back\n",
	     CPU_STALE_COLOR);
	fill_stale(b, CPU_STALE_COLOR);
	if (buf_sync(b, SYNC_CLEAN, "clean stale value") < 0)
		return -1;

	vlog("  GE fillrect writes 0x%08x (DMA touches DRAM only)\n", FILL_COLOR);
	memset(&fill, 0, sizeof(fill));
	fill.type = GE_NO_GRADIENT;
	fill.start_color = FILL_COLOR;
	memcpy(&fill.dst_buf, &b->buf, sizeof(struct mpp_buf));
	if (ge_run_fill(ge, &fill) < 0)
		return -1;

	vlog("  CPU invalidates before reading\n");
	if (buf_sync(b, SYNC_INVALID, "invalidate") < 0)
		return -1;

	bad = verify_color(b, FILL_COLOR, "test1");
	return bad;
}

static int test_cpu_to_dma(struct mpp_ge *ge, struct dmabuf *src,
			   struct dmabuf *dst)
{
	struct ge_bitblt blt;
	int bad_src, bad_dst;

	/* this round's pattern, see g_pattern_salt */
	g_pattern_salt = (unsigned int)rand();

	vlog("\n--- test2: CPU write -> DMA(GE) read ---\n");

	vlog("  CPU writes a per-pixel pseudo random pattern and cleans it\n");
	fill_pattern(src);
	if (buf_sync(src, SYNC_CLEAN, "clean pattern") < 0)
		return -1;

	vlog("  dst primed with stale 0x%08x and written back\n", DST_STALE_COLOR);
	fill_stale(dst, DST_STALE_COLOR);
	if (buf_sync(dst, SYNC_CLEAN, "clean stale value") < 0)
		return -1;

	vlog("  GE bitblt copies src -> dst (DMA reads src, writes dst)\n");
	memset(&blt, 0, sizeof(blt));
	memcpy(&blt.src_buf, &src->buf, sizeof(struct mpp_buf));
	memcpy(&blt.dst_buf, &dst->buf, sizeof(struct mpp_buf));
	if (ge_run_bitblt(ge, &blt) < 0)
		return -1;

	vlog("  CPU invalidates both buffers before reading\n");
	if (buf_sync(dst, SYNC_INVALID, "invalidate dst") < 0)
		return -1;
	if (buf_sync(src, SYNC_INVALID, "invalidate src") < 0)
		return -1;

	bad_dst = verify_pattern(dst, "test2-dst");
	bad_src = verify_pattern(src, "test2-src");

	return bad_dst + bad_src;
}

static void print_state(int i, int test1_fail, int test2_fail)
{
	static int64_t last_ms = -1;
	int64_t now = mpp_get_time_ms();

	if (last_ms < 0) {
		last_ms = now;		/* first report STATE_INTERVAL_MS from now */
		return;
	}
	if (now - last_ms < STATE_INTERVAL_MS)
		return;
	last_ms = now;

	printf("dmabuf test loop %d/%d:\n", i + 1, g_opt.loops);
	printf("\ttest1: DMA -> dma-buf -> CPU : %s (%d/%d failed)\n",
		test1_fail ? "FAIL" : "PASS", test1_fail, g_opt.loops);
	printf("\ttest2: CPU -> dma-buf -> DMA : %s (%d/%d failed)\n",
		test2_fail ? "FAIL" : "PASS", test2_fail, g_opt.loops);
}

static int check_geometry(void)
{
	unsigned long long len;

	if (g_opt.width <= 0 || g_opt.height <= 0 || g_opt.loops <= 0) {
		printf("invalid width/height/count\n");
		return -1;
	}

	if ((long long)g_opt.width * 4 > INT_MAX) {
		printf("width %d too large: stride does not fit in an int\n",
		       g_opt.width);
		return -1;
	}
	len = (unsigned long long)align_up((unsigned int)g_opt.width * 4, 8) *
	      g_opt.height;
	if (len > INT_MAX) {
		printf("geometry %dx%d needs %llu bytes, does not fit an int\n",
		       g_opt.width, g_opt.height, len);
		return -1;
	}
	return 0;
}

static int parse_args(int argc, char *argv[])
{
	int opt;

	while ((opt = getopt(argc, argv, "w:g:c:r:nvh")) != -1) {
		switch (opt) {
		case 'w':
			g_opt.width = atoi(optarg);
			break;
		case 'g':
			g_opt.height = atoi(optarg);
			break;
		case 'r':
			g_opt.range_sync = atoi(optarg);
			break;
		case 'c':
			g_opt.loops = atoi(optarg);
			break;
		case 'n':
			g_opt.no_sync = 1;
			break;
		case 'v':
			g_opt.verbose = 1;
			break;
		case 'h':
		default:
			print_help(argv[0]);
			return (opt == 'h') ? 1 : -1;
		}
	}

	return check_geometry();
}

static void print_banner(void)
{
	printf("=== mpp_dmabuf_test ===\n");
	printf("heap     : dma_heap/mpp, cached.\n");
	printf("geometry : %dx%d ARGB8888, stride %u\n", g_opt.width, g_opt.height,
	     align_up((unsigned int)g_opt.width * 4, 8));
	printf("sync     : %s\n", g_opt.no_sync ? "OFF (-n, negative control)" :
	     (g_opt.range_sync ? "dmabuf_sync_range() (SYNC_RANGE ioctl)" :
	      "dmabuf_sync()"));
	printf("loops    : %d\n", g_opt.loops);
}

/*
 * Allocates the three buffers once, then reuses them for every loop.  Returns
 * -1 if they could not be allocated, in which case there is nothing to run.
 */
static int run_tests(int heap_fd, struct mpp_ge *ge, struct test_stat *t1,
		     struct test_stat *t2)
{
	struct dmabuf b1, src, dst;
	int i, ret;

	if (buf_alloc(heap_fd, &b1) < 0)
		return -1;
	if (buf_alloc(heap_fd, &src) < 0) {
		buf_free(&b1);
		return -1;
	}
	if (buf_alloc(heap_fd, &dst) < 0) {
		buf_free(&src);
		buf_free(&b1);
		return -1;
	}

	for (i = 0; i < g_opt.loops; i++) {
		ret = test_dma_to_cpu(ge, &b1);
		if (ret != 0)
			t1->fail++;
		if (ret < 0)
			t1->err++;

		ret = test_cpu_to_dma(ge, &src, &dst);
		if (ret != 0)
			t2->fail++;
		if (ret < 0)
			t2->err++;

		print_state(i, t1->fail, t2->fail);
	}

	buf_free(&dst);
	buf_free(&src);
	buf_free(&b1);
	return 0;
}

static void print_result_line(const char *tag, const struct test_stat *t)
{
	printf("%s : %s (%d/%d failed%s)\n", tag,
	     t->fail ? "FAIL" : "PASS", t->fail, g_opt.loops,
	     t->err ? ", setup errors included" : "");
}

static int print_summary(const struct test_stat *t1, const struct test_stat *t2)
{
	/* err is a subset of fail (see run_tests()), so fail tells the story */
	int rc = (t1->fail || t2->fail) ? 1 : 0;

	printf("\n================ result ================\n");
	print_result_line("test1: DMA -> dma-buf -> CPU", t1);
	print_result_line("test2: CPU -> dma-buf -> DMA", t2);
	printf("\ndmabuf test RESULT: %s.\n", rc ? "FAIL" : "PASS");
	return rc;
}

int main(int argc, char *argv[])
{
	struct test_stat t1 = { 0, 0 }, t2 = { 0, 0 };
	struct mpp_ge *ge;
	int heap_fd, ret;

	ret = parse_args(argc, argv);
	if (ret < 0)
		return -1;
	if (ret > 0)
		return 0;

	print_banner();

	heap_fd = dmabuf_device_open();
	if (heap_fd < 0) {
		printf("[fail] dmabuf_device_open failed\n");
		return -1;
	}

	ge = mpp_ge_open();
	if (!ge) {
		printf("[fail] mpp_ge_open failed\n");
		dmabuf_device_close(heap_fd);
		return -1;
	}

	ret = run_tests(heap_fd, ge, &t1, &t2);

	mpp_ge_close(ge);
	dmabuf_device_close(heap_fd);

	/* the buffers could not be allocated, so t1/t2 say nothing */
	if (ret < 0)
		return -1;
	return print_summary(&t1, &t2);
}
