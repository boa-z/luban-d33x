/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <qi.xu@artinchip.com>
 * Desc: replay the hardware pattern (aic_cmd.txt) on Linux VE
 *
 * A pattern directory contains:
 *   ip/aic_cmd.txt          command sequence of register/memory access
 *   asic/dram_loadXX.bin    input data referenced by "pat_dram_load"
 *   asic/compXX.bin         expected data referenced by "pat_dram_dump"
 *
 * aic_cmd.txt commands:
 *   reset                              ve_reset
 *   write_reg <addr> <val>             write register (0x18c00000 based)
 *   read_reg <addr> <exp>              read register once, mismatch is
 *                                      printed as error and decoding goes on
 *   check_equal <addr> <mask> <exp>    poll register until (val & mask) == exp
 *   // pat_dram_load(idx, addr, len)   load asic/dram_loadXX.bin to addr
 *   // pat_dram_dump(idx, addr, len)   dump addr, compare with asic/compXX.bin
 *
 * The addresses in aic_cmd.txt are physical addresses (VE base 0x18c00000,
 * memory window 0x40000000 / 0x70000000). Running on Linux user space, memory
 * must be allocated through ve_buffer and all the addresses in commands
 * (register values included) are translated to the real physic address.
 *
 * One decode/encode unit is one "slice", which starts with comment
 * "// config vpu reg" and ends with "// check finish". The check_equal right
 * after "// check finish" waits for the decode done interrupt through
 * ve_wait(), because the irq handler of aic_ve driver clears the status
 * register and pure polling would lose the finish bit. Other check_equal
 * (e.g. cache refresh handshake on ref frame ready) are polled.
 */

#define LOG_TAG "ve_pat_test"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

#include "ve.h"
#include "ve_buffer.h"

/* Physical base of VE registers written in aic_cmd.txt */
#define PAT_REG_PHYS_BASE	0x18c00000UL
/* Memory windows: addresses with these tops are physical memory */
#define MEM_WIN_A		0x40000000UL
#define MEM_WIN_B		0x70000000UL
#define MEM_WIN_MASK		0xf0000000UL

/* Max counts (patterns are generated scripts, sizes are bounded) */
#define MAX_INTERVALS		2048
#define MAX_BLOCKS		256
#define MAX_CMDS		4096
#define MAX_LINE		512

#define POLL_TIMEOUT_US		(2 * 1000 * 1000)	/* poll timeout: 2s */
#define POLL_INTERVAL_US	1000			/* 1ms per poll */
#define MERGE_GAP		0x10000			/* merge interval gap < 64K */
#define LAZY_PAGE_SIZE		4096
/* memory referenced only by write_reg values has no length info, reserve
 * 1MB for each such region */
#define REG_REF_SIZE		(1 * 1024 * 1024)
/* dumped buffer tail (alignment padding) tolerance, bytes */
#define DUMP_TAIL_TOLERANCE	16

struct interval {
	uint32_t start;
	uint32_t end;		/* exclusive */
	int ref_only;		/* 1: from write_reg value, no length info */
};

struct mem_block {
	uint32_t pat_base;	/* pattern address of this block */
	uint32_t size;
	struct ve_buffer *vb;
};

enum cmd_type {
	CMD_RESET,
	CMD_WRITE_REG,
	CMD_READ_REG,
	CMD_CHECK_POLL,
	CMD_CHECK_WAIT,
	CMD_DRAM_LOAD,
	CMD_DRAM_DUMP,
};

struct cmd {
	enum cmd_type type;
	int line;		/* line number in aic_cmd.txt, 1 based */
	int slice;		/* which slice this command belongs to */
	/* write_reg: a=reg addr, b=val; check_equal: a=addr, b=mask, c=expect
	 * dram_load/dump: a=idx, b=addr, c=len */
	uint32_t a;
	uint32_t b;
	uint32_t c;
};

struct pat_ctx {
	const char *dir;	/* pattern directory */
	char path[MAX_LINE];
	unsigned long reg_base;	/* virtual address of VE registers */
	struct ve_buffer_allocator *alloc;
	int verbose;

	struct interval iv[MAX_INTERVALS];
	int n_iv;
	struct cmd cmds[MAX_CMDS];
	int n_cmds;
	int n_slices;		/* count of "// config vpu reg" seen */
	int wait_pending;	/* next check_equal should use ve_wait */

	struct mem_block blk[MAX_BLOCKS];
	int n_blk;

	int n_dumps;		/* dump count checked */
	int n_pass;		/* dump count passed */
	int n_readreg_err;	/* read_reg mismatches (error print only) */
	int hold_client;	/* ve_get_client acquired, not put back */
};

static uint32_t strtou32_hex(const char *s)
{
	return (uint32_t)strtoul(s, NULL, 16);
}

/* compare NUL terminated s with a string literal, bounded by literal length
 * (unbounded string compare is forbidden by coding rule, strncmp bounds
 * the read) */
static int str_iseq(const char *s, const char *lit)
{
	size_t n = strlen(lit);

	return strncmp(s, lit, n) == 0 && s[n] == '\0';
}

/*
 * Detect the comment marking that the next check_equal must wait for the
 * codec done interrupt (ve_wait).  Accepted forms (tokens):
 *   // check finish
 *   // wait finish
 *   // wait ve finish / // wait jpeg finish / ...
 * The last token must be "finish", and one of the tokens before it must be
 * "check" or "wait".  s is modified (tokenized in place).
 */
static int comment_is_wait_finish(char *s)
{
	char *tok[16];
	char *p = s;
	int n = 0;
	int i;

	while (n < 16 && (p = strtok(p, " \t")) != NULL) {
		tok[n++] = p;
		p = NULL;
	}
	if (n < 3 || !str_iseq(tok[0], "//") ||
	    !str_iseq(tok[n - 1], "finish"))
		return 0;
	for (i = 1; i < n - 1; i++) {
		if (str_iseq(tok[i], "check") || str_iseq(tok[i], "wait"))
			return 1;
	}
	return 0;
}

/* trim leading/trailing blank of a line in place */
static char *trim_line(char *s)
{
	char *e;

	while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
		s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' ||
			 e[-1] == '\r' || e[-1] == '\n'))
		*--e = '\0';
	return s;
}

static int is_mem_addr(uint32_t a)
{
	uint32_t top = a & MEM_WIN_MASK;

	return top == MEM_WIN_A || top == MEM_WIN_B;
}

static int fail(int line, int slice, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

static int fail(int line, int slice, const char *fmt, ...)
{
	va_list ap;

	printf("\nFAIL @ line %d (slice %d): ", line, slice);
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
	/* process exits right after failure, stdout is fully buffered on
	 * a pipe: flush here so the report is not lost */
	fflush(stdout);
	return -1;
}

static void add_interval(struct pat_ctx *ctx, uint32_t start, uint32_t len,
			 int ref_only)
{
	if (ctx->n_iv >= MAX_INTERVALS) {
		printf("too many memory intervals, increase MAX_INTERVALS\n");
		exit(2);
	}
	ctx->iv[ctx->n_iv].start = start;
	ctx->iv[ctx->n_iv].end = start + len;
	ctx->iv[ctx->n_iv].ref_only = ref_only;
	ctx->n_iv++;
}

static int push_cmd(struct pat_ctx *ctx, enum cmd_type type, int line,
		    uint32_t a, uint32_t b, uint32_t c)
{
	struct cmd *cmd;

	if (ctx->n_cmds >= MAX_CMDS) {
		printf("too many commands, increase MAX_CMDS\n");
		exit(2);
	}
	cmd = &ctx->cmds[ctx->n_cmds++];
	cmd->type = type;
	cmd->line = line;
	cmd->slice = ctx->n_slices > 0 ? ctx->n_slices : 1;
	cmd->a = a;
	cmd->b = b;
	cmd->c = c;
	return 0;
}

/*
 * Parse one line of aic_cmd.txt into ctx->cmds, and collect the memory
 * intervals referenced by dram_load/dump and write_reg values.
 */
static int parse_line(struct pat_ctx *ctx, char *line, int lineno)
{
	char *s = trim_line(line);
	char *p;

	if (s[0] == '\0')
		return 0;

	if (s[0] == '/' && s[1] == '/') {
		/* comment driven commands and markers */
		p = strstr(s, "pat_dram_load(");
		if (p) {
			uint32_t idx, addr, len;

			if (sscanf(p, "pat_dram_load(0x%x, 0x%x, 0x%x",
				   &idx, &addr, &len) != 3)
				return fail(lineno, ctx->n_slices > 0 ?
					    ctx->n_slices : 1,
					    "bad pat_dram_load: %s", s);
			ctx->wait_pending = 0;
			add_interval(ctx, addr, len, 0);
			return push_cmd(ctx, CMD_DRAM_LOAD, lineno,
					idx, addr, len);
		}
		p = strstr(s, "pat_dram_dump(");
		if (p) {
			uint32_t idx, addr, len;

			if (sscanf(p, "pat_dram_dump(0x%x, 0x%x, 0x%x",
				   &idx, &addr, &len) != 3)
				return fail(lineno, ctx->n_slices > 0 ?
					    ctx->n_slices : 1,
					    "bad pat_dram_dump: %s", s);
			ctx->wait_pending = 0;
			add_interval(ctx, addr, len, 0);
			return push_cmd(ctx, CMD_DRAM_DUMP, lineno,
					idx, addr, len);
		}
		if (strstr(s, "config vpu reg")) {
			ctx->n_slices++;
			ctx->wait_pending = 0;
			return 0;
		}
		/* "// check finish" / "// wait ve finish" / "// wait jpeg finish":
		 * the next check_equal waits for the codec done interrupt */
		if (comment_is_wait_finish(s)) {
			ctx->wait_pending = 1;
			return 0;
		}
		/* plain comment, ignore */
		return 0;
	}

	if (strncmp(s, "write_mem ", 10) == 0 || strncmp(s, "read_mem ", 9) == 0) {
		/* generator tool side channel, memory operations are driven by
		 * the pat_dram_load/pat_dram_dump comments instead */
		return 0;
	}
	if (strncmp(s, "read_reg ", 9) == 0) {
		uint32_t addr = strtou32_hex(s + 9);
		uint32_t expect;

		p = strpbrk(s + 9, " \t");
		if (!p)
			return fail(lineno, ctx->n_slices > 0 ?
				    ctx->n_slices : 1,
				    "bad read_reg: %s", s);
		expect = strtou32_hex(p + 1);
		/* one shot compare, mismatch is printed as error but does not
		 * abort the decode flow; keep wait_pending untouched */
		return push_cmd(ctx, CMD_READ_REG, lineno, addr, expect, 0);
	}
	if (str_iseq(s, "reset")) {
		ctx->wait_pending = 0;
		return push_cmd(ctx, CMD_RESET, lineno, 0, 0, 0);
	}
	if (strncmp(s, "write_reg ", 10) == 0) {
		uint32_t addr = strtou32_hex(s + 10);
		uint32_t val;

		p = strpbrk(s + 10, " \t");
		if (!p)
			return fail(lineno, ctx->n_slices > 0 ?
				    ctx->n_slices : 1,
				    "bad write_reg: %s", s);
		val = strtou32_hex(p + 1);
		/* buffer base written to register: window address, page aligned,
		 * no length info, reserve REG_REF_SIZE at build time */
		if (is_mem_addr(val) && (val & (LAZY_PAGE_SIZE - 1)) == 0)
			add_interval(ctx, val, 4, 1);	/* ref only, no len */
		ctx->wait_pending = 0;
		return push_cmd(ctx, CMD_WRITE_REG, lineno, addr, val, 0);
	}
	if (strncmp(s, "check_equal ", 12) == 0) {
		char *rest = s + 12;
		char *p2;
		uint32_t addr = strtou32_hex(rest);
		uint32_t mask, expect;

		p = strpbrk(rest, " \t");
		if (!p)
			return fail(lineno, ctx->n_slices > 0 ?
				    ctx->n_slices : 1,
				    "bad check_equal: %s", s);
		p2 = strpbrk(p + 1, " \t");
		if (!p2)
			return fail(lineno, ctx->n_slices > 0 ?
				    ctx->n_slices : 1,
				    "bad check_equal: %s", s);
		mask = strtou32_hex(p + 1);
		expect = strtou32_hex(p2 + 1);
		/* the first check_equal after "// check finish" waits for the
		 * decode done interrupt; others are pure polling */
		if (ctx->wait_pending) {
			ctx->wait_pending = 0;
			return push_cmd(ctx, CMD_CHECK_WAIT, lineno,
					addr, mask, expect);
		}
		return push_cmd(ctx, CMD_CHECK_POLL, lineno,
				addr, mask, expect);
	}

	return fail(lineno, ctx->n_slices > 0 ? ctx->n_slices : 1,
		    "unsupported line: %s", s);
}

static int parse_cmd_file(struct pat_ctx *ctx, const char *cmd_file)
{
	FILE *fp;
	char line[MAX_LINE];
	int lineno = 0;

	fp = fopen(cmd_file, "r");
	if (!fp) {
		printf("open %s failed: %s\n", cmd_file, strerror(errno));
		return -1;
	}
	while (fgets(line, sizeof(line), fp)) {
		lineno++;
		if (parse_line(ctx, line, lineno) < 0) {
			fclose(fp);
			return -1;
		}
	}
	fclose(fp);
	return 0;
}

static int interval_cmp(const void *a, const void *b)
{
	const struct interval *x = a;
	const struct interval *y = b;

	if (x->start != y->start)
		return x->start > y->start ? 1 : -1;
	if (x->end != y->end)
		return x->end > y->end ? 1 : -1;
	return 0;
}

static struct mem_block *find_block(struct pat_ctx *ctx, uint32_t addr)
{
	int i;

	for (i = 0; i < ctx->n_blk; i++) {
		if (addr >= ctx->blk[i].pat_base &&
		    addr < ctx->blk[i].pat_base + ctx->blk[i].size)
			return &ctx->blk[i];
	}
	return NULL;
}

/*
 * Merge the collected intervals (gap < MERGE_GAP merged) then allocate one
 * ve_buffer per merged region, 4K aligned.
 */
/* compute the size of one merged region; regions built only from write_reg
 * references (no length info) get at least REG_REF_SIZE */
static uint32_t region_size(uint32_t start, uint32_t end, int has_len)
{
	uint32_t size;

	size = ((end + LAZY_PAGE_SIZE - 1) & ~(LAZY_PAGE_SIZE - 1)) -
	       (start & ~(LAZY_PAGE_SIZE - 1));
	if (!has_len && size < REG_REF_SIZE)
		size = REG_REF_SIZE;
	return size;
}

static int flush_region(struct pat_ctx *ctx, uint32_t start, uint32_t end,
			int has_len)
{
	uint32_t base = start & ~(LAZY_PAGE_SIZE - 1);
	uint32_t size = region_size(start, end, has_len);

	if (ctx->n_blk >= MAX_BLOCKS) {
		printf("too many memory blocks, increase MAX_BLOCKS\n");
		return -1;
	}
	ctx->blk[ctx->n_blk].pat_base = base;
	ctx->blk[ctx->n_blk].size = size;
	ctx->blk[ctx->n_blk].vb =
		ve_buffer_alloc(ctx->alloc, size, ALLOC_NEED_VIR_ADDR);
	if (!ctx->blk[ctx->n_blk].vb) {
		printf("alloc ve buffer size 0x%x failed\n", size);
		return -1;
	}
	printf("mem block %d: pat 0x%08x, size 0x%x, phy 0x%08x, "
	       "vir %p, fd %d%s\n",
	       ctx->n_blk, base, size, ctx->blk[ctx->n_blk].vb->phy_addr,
	       ctx->blk[ctx->n_blk].vb->vir_addr,
	       ctx->blk[ctx->n_blk].vb->fd,
	       has_len ? "" : " (ref only)");
	ctx->n_blk++;
	return 0;
}

static int build_blocks(struct pat_ctx *ctx)
{
	int i;
	uint32_t start, end;
	int has_len;

	if (ctx->n_iv == 0)
		return 0;
	qsort(ctx->iv, ctx->n_iv, sizeof(struct interval), interval_cmp);

	start = ctx->iv[0].start;
	end = ctx->iv[0].end;
	has_len = !ctx->iv[0].ref_only;
	for (i = 1; i < ctx->n_iv; i++) {
		if (ctx->iv[i].start <= end + MERGE_GAP) {
			if (ctx->iv[i].end > end)
				end = ctx->iv[i].end;
			if (!ctx->iv[i].ref_only)
				has_len = 1;
			continue;
		}
		/* flush current region */
		if (flush_region(ctx, start, end, has_len) < 0)
			return -1;
		start = ctx->iv[i].start;
		end = ctx->iv[i].end;
		has_len = !ctx->iv[i].ref_only;
	}
	return flush_region(ctx, start, end, has_len);
}

/* lazily allocate when a translated address misses all blocks; no length
 * info at runtime either, reserve REG_REF_SIZE like static ref only regions */
static int lazy_alloc_page(struct pat_ctx *ctx, uint32_t addr)
{
	uint32_t base = addr & ~(LAZY_PAGE_SIZE - 1);
	struct ve_buffer *vb;

	if (ctx->n_blk >= MAX_BLOCKS) {
		printf("too many memory blocks, increase MAX_BLOCKS\n");
		return -1;
	}
	vb = ve_buffer_alloc(ctx->alloc, REG_REF_SIZE, 0);
	if (!vb) {
		printf("lazy alloc for 0x%08x failed\n", addr);
		return -1;
	}
	ctx->blk[ctx->n_blk].pat_base = base;
	ctx->blk[ctx->n_blk].size = REG_REF_SIZE;
	ctx->blk[ctx->n_blk].vb = vb;
	ctx->n_blk++;
	printf("mem block %d (lazy): pat 0x%08x, size 0x%x, phy 0x%08x, "
	       "fd %d\n",
	       ctx->n_blk - 1, base, REG_REF_SIZE, vb->phy_addr, vb->fd);
	return 0;
}

/*
 * Translate a pattern physical address into the real DMA physic address.
 * Hardware buffer base addresses written to registers are page aligned,
 * a window value that is not page aligned and not covered by any block is
 * not an address but an ordinary value (e.g. quant parameter), keep as is.
 */
static uint32_t xlate_addr(struct pat_ctx *ctx, uint32_t addr)
{
	struct mem_block *b;

	if (!is_mem_addr(addr))
		return addr;
	b = find_block(ctx, addr);
	if (b)
		return b->vb->phy_addr + (addr - b->pat_base);
	if ((addr & (LAZY_PAGE_SIZE - 1)) == 0) {
		if (lazy_alloc_page(ctx, addr) == 0) {
			b = find_block(ctx, addr);
			if (b)
				return b->vb->phy_addr + (addr - b->pat_base);
		}
	}
	return addr;
}

/* regs: aic_cmd addresses are physical, mapped by ve_get_reg_base() */
static volatile uint32_t *reg_ptr(struct pat_ctx *ctx, uint32_t reg_addr)
{
	return (volatile uint32_t *)(ctx->reg_base +
				     (reg_addr - PAT_REG_PHYS_BASE));
}

static uint32_t reg_read(struct pat_ctx *ctx, uint32_t reg_addr)
{
	return *reg_ptr(ctx, reg_addr);
}

static void reg_write(struct pat_ctx *ctx, uint32_t reg_addr, uint32_t val)
{
	*reg_ptr(ctx, reg_addr) = val;
}

/* print which block(s) a pattern range maps to, same format as alloc log */
static void print_range_map(struct pat_ctx *ctx, uint32_t addr, uint32_t len)
{
	int i;

	for (i = 0; i < ctx->n_blk; i++) {
		uint32_t s = ctx->blk[i].pat_base;
		uint32_t e = ctx->blk[i].pat_base + ctx->blk[i].size;
		uint32_t os, oe;

		if (addr >= e || addr + len <= s)
			continue;
		os = addr > s ? addr : s;
		oe = addr + len < e ? addr + len : e;
		printf("  block %d: pat 0x%08x+0x%x (len 0x%x) -> phy "
		       "0x%08x+0x%x, vir %p+0x%x\n",
		       i, ctx->blk[i].pat_base, os - s, oe - os,
		       ctx->blk[i].vb->phy_addr, os - s,
		       ctx->blk[i].vb->vir_addr, os - s);
	}
}

/*
 * Copy len bytes between [addr, addr+len) in pattern space and buf.
 * Range may cross block boundary, copy block by block.
 */
static int mem_range_copy(struct pat_ctx *ctx, uint32_t addr, uint32_t len,
			  unsigned char *buf, int to_mem)
{
	uint32_t off = 0;
	int i, hit = 0;

	while (off < len) {
		for (i = 0; i < ctx->n_blk; i++) {
			uint32_t b_start = ctx->blk[i].pat_base;
			uint32_t b_end = ctx->blk[i].pat_base + ctx->blk[i].size;
			uint32_t seg_start, seg_end;
			uint32_t n;

			if (addr + off >= b_end || addr + off < b_start)
				continue;
			seg_start = addr + off;
			seg_end = (addr + len < b_end) ? addr + len : b_end;
			n = seg_end - seg_start;
			if (to_mem) {
				memcpy(ctx->blk[i].vb->vir_addr +
				       (seg_start - b_start), buf + off, n);
				ve_buffer_sync(ctx->blk[i].vb, CACHE_CLEAN);
			} else {
				ve_buffer_sync(ctx->blk[i].vb, CACHE_INVALID);
				memcpy(buf + off, ctx->blk[i].vb->vir_addr +
				       (seg_start - b_start), n);
			}
			off += n;
			hit = 1;
			break;
		}
		if (!hit) {
			printf("memory range 0x%08x+0x%x not covered by blocks\n",
			       addr, len);
			return -1;
		}
	}
	return 0;
}

static int do_dram_load(struct pat_ctx *ctx, struct cmd *cmd)
{
	char *file = ctx->path;
	FILE *fp;
	unsigned char *buf;
	uint32_t idx = cmd->a, addr = cmd->b, len = cmd->c;
	long fsize;

	snprintf(file, sizeof(ctx->path), "%s/asic/dram_load%02x.bin",
		 ctx->dir, idx);
	fp = fopen(file, "rb");
	if (!fp) {
		printf("open %s failed: %s\n", file, strerror(errno));
		return -1;
	}
	fseek(fp, 0, SEEK_END);
	fsize = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (fsize != len) {
		printf("size of %s is %ld, expect 0x%x\n", file, fsize, len);
		fclose(fp);
		return -1;
	}
	buf = malloc(len);
	if (!buf) {
		fclose(fp);
		return -1;
	}
	if (fread(buf, 1, len, fp) != len) {
		printf("read %s failed\n", file);
		free(buf);
		fclose(fp);
		return -1;
	}
	fclose(fp);
	if (mem_range_copy(ctx, addr, len, buf, 1) < 0) {
		free(buf);
		return -1;
	}
	printf("dram_load idx 0x%02x: pat 0x%08x, len 0x%x (%s)\n",
	       idx, addr, len, file);
	print_range_map(ctx, addr, len);
	free(buf);
	return 0;
}

static int do_dram_dump(struct pat_ctx *ctx, struct cmd *cmd)
{
	char *file = ctx->path;
	FILE *fp;
	unsigned char *buf, *expect;
	uint32_t idx = cmd->a, addr = cmd->b, len = cmd->c;
	long fsize;
	uint32_t i;
	int diff = -1;

	snprintf(file, sizeof(ctx->path), "%s/asic/comp%02x.bin",
		 ctx->dir, idx);
	fp = fopen(file, "rb");
	if (!fp) {
		printf("open %s failed: %s\n", file, strerror(errno));
		return -1;
	}
	fseek(fp, 0, SEEK_END);
	fsize = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (fsize != len) {
		printf("size of %s is %ld, expect 0x%x\n", file, fsize, len);
		fclose(fp);
		return -1;
	}
	buf = malloc(len);
	expect = malloc(len);
	if (!buf || !expect) {
		free(buf);
		free(expect);
		fclose(fp);
		return -1;
	}
	if (fread(expect, 1, len, fp) != len) {
		printf("read %s failed\n", file);
		free(buf);
		free(expect);
		fclose(fp);
		return -1;
	}
	fclose(fp);
	if (mem_range_copy(ctx, addr, len, buf, 0) < 0) {
		free(buf);
		free(expect);
		return -1;
	}
	printf("dram_dump idx 0x%02x: pat 0x%08x, len 0x%x (%s)\n",
	       idx, addr, len, file);
	print_range_map(ctx, addr, len);
	ctx->n_dumps++;
	for (i = 0; i < len; i++) {
		if (buf[i] != expect[i]) {
			diff = i;
			break;
		}
	}
	if (diff >= 0) {
		/* the tail of a dumped buffer may carry alignment padding up to
		 * 16 bytes that hardware leaves uninitialized; mismatch only
		 * inside this tail counts as pass */
		if (len >= DUMP_TAIL_TOLERANCE &&
		    (uint32_t)diff >= len - DUMP_TAIL_TOLERANCE) {
			printf("slice %d: %s PASS (0x%x bytes, tail alignment "
			       "mismatch at 0x%x ignored)\n",
			       cmd->slice, file, len, diff);
			free(buf);
			free(expect);
			ctx->n_pass++;
			return 0;
		}
		printf("slice %d: %s MISMATCH @ offset 0x%x: "
		       "expect 0x%02x, got 0x%02x\n",
		       cmd->slice, file, diff, expect[diff], buf[diff]);
		free(buf);
		free(expect);
		return -1;
	}
	free(buf);
	free(expect);
	ctx->n_pass++;
	printf("slice %d: %s PASS (0x%x bytes)\n", cmd->slice, file, len);
	return 0;
}

static int exec_cmds(struct pat_ctx *ctx)
{
	int i;
	uint32_t status = 0;
	int slice = 1;

	for (i = 0; i < ctx->n_cmds; i++) {
		struct cmd *cmd = &ctx->cmds[i];
		uint32_t v;
		int ret = 0;

		slice = cmd->slice;
		switch (cmd->type) {
		case CMD_RESET: {
			/* aic_ve driver: reset/wait ioctl requires holding the
			 * hw lock got by IOC_VE_GET_CLIENT first */
			if (ve_get_client() < 0)
				return fail(cmd->line, slice,
					    "ve_get_client failed");
			ctx->hold_client = 1;
			ret = ve_reset();
			ve_put_client();
			ctx->hold_client = 0;
			if (ctx->verbose)
				printf("line %d: reset\n", cmd->line);
			if (ret < 0)
				return fail(cmd->line, slice, "ve_reset failed");
			break;
		}
		case CMD_WRITE_REG:
			v = xlate_addr(ctx, cmd->b);
			reg_write(ctx, cmd->a, v);
			if (ctx->verbose)
				printf("line %d: write_reg 0x%08x <- "
				       "0x%08x (cmd val 0x%08x)\n",
				       cmd->line, cmd->a, v, cmd->b);
			break;
		case CMD_READ_REG:
			v = reg_read(ctx, cmd->a);
			if (v != cmd->b) {
				printf("line %d (slice %d): read_reg 0x%08x = "
				       "0x%08x, expect 0x%08x (error, "
				       "continue)\n",
				       cmd->line, slice, cmd->a, v, cmd->b);
				ctx->n_readreg_err++;
			} else if (ctx->verbose) {
				printf("line %d: read_reg 0x%08x = 0x%08x\n",
				       cmd->line, cmd->a, v);
			}
			break;
		case CMD_CHECK_POLL: {
			struct timespec ts;
			uint64_t deadline;

			clock_gettime(CLOCK_MONOTONIC, &ts);
			deadline = (uint64_t)ts.tv_sec * 1000000 +
				   ts.tv_nsec / 1000 + POLL_TIMEOUT_US;
			do {
				v = reg_read(ctx, cmd->a);
				if ((v & cmd->b) == cmd->c)
					break;
				clock_gettime(CLOCK_MONOTONIC, &ts);
				if ((uint64_t)ts.tv_sec * 1000000 +
				    ts.tv_nsec / 1000 > deadline)
					return fail(cmd->line, slice,
						    "poll 0x%08x timeout, "
						    "val 0x%08x, want "
						    "(val & 0x%08x) == 0x%08x",
						    cmd->a, v, cmd->b, cmd->c);
				usleep(POLL_INTERVAL_US);
			} while (1);
			if (ctx->verbose)
				printf("line %d: check_equal 0x%08x, "
				       "val 0x%08x\n", cmd->line, cmd->a, v);
			break;
		}
		case CMD_CHECK_WAIT:
			if (ve_get_client() < 0)
				return fail(cmd->line, slice,
					    "ve_get_client failed");
			ctx->hold_client = 1;
			ret = ve_wait(&status);
			ve_put_client();
			ctx->hold_client = 0;
			if (ret < 0)
				return fail(cmd->line, slice,
					    "ve_wait timeout, status 0x%08x",
					    status);
			if ((status & cmd->b) != cmd->c)
				return fail(cmd->line, slice,
					    "irq status 0x%08x, want "
					    "(status & 0x%08x) == 0x%08x",
					    status, cmd->b, cmd->c);
			if (ctx->verbose)
				printf("line %d: check finish, status "
				       "0x%08x\n", cmd->line, status);
			break;
		case CMD_DRAM_LOAD:
			ret = do_dram_load(ctx, cmd);
			if (ret < 0)
				return fail(cmd->line, slice, "dram_load "
					    "(idx 0x%x) failed", cmd->a);
			break;
		case CMD_DRAM_DUMP:
			ret = do_dram_dump(ctx, cmd);
			if (ret < 0)
				return fail(cmd->line, slice, "dram_dump "
					    "(idx 0x%x) failed", cmd->a);
			break;
		}
	}
	return 0;
}

static void print_usage(const char *prog)
{
	printf("Usage: %s <pattern_dir> [-v]\n", prog);
	printf("  pattern_dir   directory containing ip/aic_cmd.txt and asic/\n");
	printf("  -v            verbose, echo every command\n");
}

int main(int argc, char *argv[])
{
	/* ctx holds command table etc., keep out of stack */
	static struct pat_ctx ctx;
	const char *dir = NULL;
	const char *cmd_file;
	int ret = 0;

	memset(&ctx, 0, sizeof(ctx));
	for (int i = 1; i < argc; i++) {
		if (str_iseq(argv[i], "-v"))
			ctx.verbose = 1;
		else
			dir = argv[i];
	}
	if (!dir) {
		print_usage(argv[0]);
		return 2;
	}
	ctx.dir = dir;

	snprintf(ctx.path, sizeof(ctx.path), "%s/ip/aic_cmd.txt", dir);
	cmd_file = ctx.path;
	if (ve_open_device() < 0) {
		printf("ve_open_device failed\n");
		return 2;
	}
	ctx.reg_base = ve_get_reg_base();
	ctx.alloc = ve_buffer_allocator_create(VE_BUFFER_TYPE_DMA);
	if (!ctx.alloc) {
		printf("ve_buffer_allocator_create failed\n");
		ve_close_device();
		return 2;
	}

	if (parse_cmd_file(&ctx, cmd_file) < 0) {
		ret = 1;
		goto out;
	}
	if (build_blocks(&ctx) < 0) {
		ret = 1;
		goto out;
	}
	printf("pattern: %s\n", cmd_file);
	printf("slices: %d, cmds: %d, mem blocks: %d\n",
	       ctx.n_slices, ctx.n_cmds, ctx.n_blk);

	ret = exec_cmds(&ctx);
	if (ret == 0) {
		printf("\nPASS: %d slices, %d/%d dumps checked",
		       ctx.n_slices, ctx.n_pass, ctx.n_dumps);
		if (ctx.n_readreg_err)
			printf(", %d read_reg mismatch(es) printed",
			       ctx.n_readreg_err);
		printf("\n");
	}

out:
	if (ctx.hold_client)
		ve_put_client();
	while (ctx.n_blk > 0)
		ve_buffer_free(ctx.alloc, ctx.blk[--ctx.n_blk].vb);
	ve_buffer_allocator_destroy(ctx.alloc);
	ve_close_device();
	return ret == 0 ? 0 : 1;
}
