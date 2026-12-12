/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jianye.liang@artinchip.com>
 *  Desc: MPEG1/2/4 decode time split (software parse vs VE job) test aid
 */

#ifndef _MPEG_TIME_STAT_H_
#define _MPEG_TIME_STAT_H_

/*
 * MPEG1/2/4 decode time split (software parse vs VE job), test aid.
 *
 * One picture is measured as, all in us:
 *
 *   gap   previous picture done   -> picture header parse start
 *         (packet dequeue, VOP/VOL header, frame manager, render back pressure)
 *   hdr   picture parse start     -> macroblock parse start
 *   mb    macroblock parse start  -> macroblock parse done
 *         (slice headers, VLD of MB headers/coefficients, mb config table)
 *   drain submit helper entered   -> deferred wait window (MPEG4 and MPEG12
 *         I/P overlap: the previous job is waited for here, after this parse)
 *   save  submit helper entered   -> mb config table sync done (cache clean)
 *   reg   table sync done         -> VE job submitted (12~14 register blocks)
 *   hw    VE job submitted        -> interrupt (engine execution)
 *   post  interrupt               -> after submit processing
 *         (MPEG12: mb config table memset)
 *   wait  time actually blocked inside the ve_wait() ioctl
 *
 *   sw = hdr + mb + save + reg
 *   synchronous (MPEG12 B/EOS, 311, MPEG4 B pictures): gap + sw + hw + post
 *   engine path (MPEG4, MPEG12 I/P: the job overlaps the next parse, so hw
 *   is hidden): gap + sw + drain + post,  drain >= wait
 *   'hw' is the job's wall window only; on the overlapped path it contains the
 *   next picture's parse.
 *
 * MPEG4 splits 'mb' further, each level adding up to the one above it:
 * mpeg_ts_mb_phase, then mpeg_ts_tab_phase and mpeg_ts_parse_phase, then
 * mpeg_ts_blk_phase inside 'blk'.  Marks inside a macroblock are taken in ns
 * (a phase is well below a us), the printed numbers are per picture, in us.
 *
 * MPEG1/2 split 'mb' into mpeg12_mb_phase and, inside 'blk', into
 * mpeg12_blk_phase (DC, AC, rest).
 *
 * MPEG_DEC_TIME_STAT = 0 : everything below compiles to nothing (default)
 *                      1 : collect the times and print one line every
 *                          MPEG_TS_PRINT_EVERY pictures plus a summary
 *
 * Set it to 1 and rebuild libmpp_decoder to run the test, back to 0 afterwards.
 */
#ifndef MPEG_DEC_TIME_STAT
#define MPEG_DEC_TIME_STAT	0
#endif

/* one line every N pictures, the serial console is slow */
#ifndef MPEG_TS_PRINT_EVERY
#define MPEG_TS_PRINT_EVERY	30
#endif

/* picture types of the per type statistics */
enum mpeg_ts_type {
	MPEG_TS_I = 0,
	MPEG_TS_P,
	MPEG_TS_B,
	MPEG_TS_OTHER,
	MPEG_TS_TYPE_NUM
};

/* MPEG4: 'mb' (the dominant cost) split per macroblock, the three add up to it */
enum mpeg_ts_mb_phase {
	MPEG_TS_MB_CLEAR = 0,	// per macroblock coefficient matrix clear
	MPEG_TS_MB_PARSE,	// macroblock header + MV + coefficient VLD
	MPEG_TS_MB_TAB,		// mb_cfg table build (mp4_set_mb_info)
	MPEG_TS_MB_PHASE_NUM
};

/* MPEG4: 'table' (MPEG_TS_MB_TAB) split into its three steps, they add up to it */
enum mpeg_ts_tab_phase {
	MPEG_TS_TAB_MBINFO = 0,	// mb_type / ref idx / MV / pred descriptors
	MPEG_TS_TAB_COEFFS,	// coefficient table (config_mb_coeffs)
	MPEG_TS_TAB_HEADER,	// mb_cfg header word (write_mb_info_header)
	MPEG_TS_TAB_PHASE_NUM
};

/*
 * MPEG4: 'parse' (macroblock_?_vop) split once more; MPEG_TS_PARSE_REST takes
 * what is left (trace, quantizer store, position advance, early exits), so the
 * six add up to the parse part of the mb segment.
 */
enum mpeg_ts_parse_phase {
	MPEG_TS_PARSE_HDR = 0,	// MB header bits (mcbpc/cbpy/cbp/quant/interlace)
	MPEG_TS_PARSE_MV,	// motion vector VLD + predictor rescue
	MPEG_TS_PARSE_MC,	// reconstruction helper (chroma MV rounding)
	MPEG_TS_PARSE_BLK,	// the six blocks (block_intra / block_inter)
	MPEG_TS_PARSE_SKIP,	// skipped (not coded) macroblock, all of it
	MPEG_TS_PARSE_REST,	// trace, quant store, position advance, early exits
	MPEG_TS_PARSE_PHASE_NUM
};

/*
 * MPEG4: 'blk' part of the parse, split once more.  The marks sit in
 * block_intra() / block_inter(), which run once per coded block, so the sum of
 * the three also holds the block entry and the coefficient clear.  The stamps
 * are sampled (MPEG_TS_SAMPLE_STEP), MPEG_TS_BLK_SPLIT 0 removes them entirely
 * if a run without any of this is wanted.
 */
enum mpeg_ts_blk_phase {
	MPEG_TS_BLK_VLD = 0,	// DC/AC coefficient VLD (+ inverse quant for inter)
	MPEG_TS_BLK_PRED,	// intra DC/AC prediction and rescaling
	MPEG_TS_BLK_SAVE,	// block store (mpeg_save_mb_coeff)
	MPEG_TS_BLK_PHASE_NUM
};

/* MPEG1/2: 'mb' split per macroblock; slice/start code overhead excluded */
enum mpeg12_mb_phase {
	MPEG12_MB_ADDR = 0,	// MB address increment VLC
	MPEG12_MB_SKIP,		// skipped macroblocks (mb_cfg config + header each)
	MPEG12_MB_HEADER,	// mb_type / dct_type / qscale / cbp
	MPEG12_MB_MV,		// motion vector VLD + prediction
	MPEG12_MB_TAB,		// mb_cfg descriptor build (config_mpeg12_mb_info)
	MPEG12_MB_BLK,		// the six blocks: DC/AC VLD + coefficient emit
	MPEG12_MB_REST,		// mb_cfg header word, position bookkeeping
	MPEG12_MB_PHASE_NUM
};

/* MPEG1/2: 'blk' split per coded block */
enum mpeg12_blk_phase {
	MPEG12_BLK_DC = 0,	// decode_dc: DC VLD + emit
	MPEG12_BLK_AC,		// decode_ac / mpeg2_inter_decode_ac: AC VLD + emit
	MPEG12_BLK_REST,	// block entry/exit, uncoded block, debug dump
	MPEG12_BLK_PHASE_NUM
};

#ifndef MPEG_TS_BLK_SPLIT
#define MPEG_TS_BLK_SPLIT	1
#endif

/*
 * Timestamp source: 0 = clock_gettime(CLOCK_MONOTONIC), 1 = the RISC-V cycle
 * counter.  The cycle counter costs a few cycles instead of a few hundred ns,
 * but user mode rdcycle traps (SIGILL) unless the kernel allows it - run
 * mpp_ts_rdcycle_probe.c on the target first, then set this to 1.
 * MPEG_TS_CPU_MHZ only scales the cycle counter into the ns the printouts use.
 */
#ifndef MPEG_TS_CLK
#define MPEG_TS_CLK	0
#endif
#ifndef MPEG_TS_CPU_MHZ
#define MPEG_TS_CPU_MHZ	1200
#endif

/*
 * The per macroblock and per block timers are taken on one out of
 * MPEG_TS_SAMPLE_STEP macroblocks, and the sums are divided by the number of
 * sampled units, so the stamp cost does not dominate what it measures.
 * 1 = every unit (only sane with MPEG_TS_CLK 1).
 */
#ifndef MPEG_TS_SAMPLE_STEP
#define MPEG_TS_SAMPLE_STEP	32
#endif
#define MPEG_TS_SAMPLED(n)	(((n)++ % MPEG_TS_SAMPLE_STEP) == 0)

#if MPEG_DEC_TIME_STAT

#include <time.h>
#include <stdio.h>
#include "mpp_log.h"

/* raw timestamp: ns of CLOCK_MONOTONIC, or the cycle counter (MPEG_TS_CLK) */
static inline unsigned long long mpeg_ts_raw(void)
{
#if MPEG_TS_CLK
	unsigned long c;

	__asm__ __volatile__("rdcycle %0" : "=r"(c));
	return c;
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned long long)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
#endif
}

static inline unsigned long long mpeg_ts_us(void)
{
	return mpeg_ts_raw() / (MPEG_TS_CLK ? MPEG_TS_CPU_MHZ : 1000);
}

/* time stamp in nanoseconds, for the marks taken inside a macroblock */
static inline unsigned long long mpeg_ts_ns(void)
{
#if MPEG_TS_CLK
	return mpeg_ts_raw() * 1000 / MPEG_TS_CPU_MHZ;
#else
	return mpeg_ts_raw();
#endif
}

/* cost of one timestamp on this board, measured once for the summary */
static inline unsigned long long mpeg_ts_cost_ns(void)
{
	unsigned long long t0 = mpeg_ts_ns(), t1;
	unsigned int i, n = 2000;

	for (i = 0; i < n; i++)
		mpeg_ts_raw();
	t1 = mpeg_ts_ns();
	return (t1 - t0) / (n + 1);
}

struct mpeg_time_stat {
	/* marks of the picture being decoded right now */
	unsigned long long pic_start;	// picture parse start
	unsigned long long parse_start;	// macroblock parse start
	unsigned long long parse_done;	// macroblock parse done
	unsigned long long slice_entry;	// submit helper entered
	unsigned long long save_done;	// mb config table sync done
	unsigned long long last_done;	// VE job finished, post pending
	unsigned long long last_post_end; // end of the previous picture
	unsigned long long defer_submit; // submit of an overlapped job, next 'gap' anchor
	int post_in_tot;		// 'post' is not inside the drain window

	/* last closed picture, for the print */
	unsigned long long last_gap, last_hdr, last_mb, last_drain, last_save;
	unsigned long long last_reg, last_hw, last_post;
	int last_type;

	/* sums over the measured pictures */
	unsigned long long hdr_sum;
	unsigned long long mb_sum;
	unsigned long long drain_sum;	// deferred wait window (overlapped path)
	unsigned long long save_sum;
	unsigned long long reg_sum;
	unsigned long long hw_sum;
	unsigned long long wait_sum;	// time blocked inside ve_wait()
	unsigned long long post_sum;
	unsigned long long gap_sum;
	unsigned long long sw_sum;	// hdr + mb + save + reg
	unsigned long long tot_sum;	// critical path of one picture
	unsigned int frames;

	/* per picture type (I / P / B / other) */
	unsigned long long sw_type[MPEG_TS_TYPE_NUM];
	unsigned long long hw_type[MPEG_TS_TYPE_NUM];
	unsigned int type_frames[MPEG_TS_TYPE_NUM];
	/* pictures whose job was hidden: their 'hw' window contains the next
	 * picture's parse, so it is not engine time and is kept apart */
	unsigned long long jobwin_sum;
	unsigned long long jobwin_type[MPEG_TS_TYPE_NUM];
	unsigned int hidden_type[MPEG_TS_TYPE_NUM];
	unsigned int hidden_frames;
	unsigned int hw_frames;		// pictures an engine time was measured on

	/* MPEG4: mb split, one row per picture type (I and P differ a lot,
	 * mixing them would hide the effect of a change) */
	unsigned long long mb_phase_sum[MPEG_TS_TYPE_NUM][MPEG_TS_MB_PHASE_NUM];
	unsigned long long mb_mark;	// ns, timestamp of the phase being timed
	int cur_type;			// type of the picture being timed

	/* MPEG4: table split, one row per picture type */
	unsigned long long tab_phase_sum[MPEG_TS_TYPE_NUM][MPEG_TS_TAB_PHASE_NUM];
	unsigned long long tab_mark;	// ns, timestamp of the phase being timed

	/* MPEG4: parse split, one row per picture type */
	unsigned long long parse_phase_sum[MPEG_TS_TYPE_NUM][MPEG_TS_PARSE_PHASE_NUM];
	unsigned long long parse_mark;	// ns, timestamp of the phase being timed

	/* MPEG4: block split (MPEG_TS_BLK_SPLIT), one row per picture type.
	 * blk_on is armed around the block loop; paths that do not arm it
	 * (short video header, data partitioning) book nothing */
	unsigned long long blk_phase_sum[MPEG_TS_TYPE_NUM][MPEG_TS_BLK_PHASE_NUM];
	unsigned long long blk_mark;	// ns, timestamp of the phase being timed
	int blk_on;
	/* work units of the blk split, one row per picture type: coefficients
	 * decoded (vld) and blocks timed, for the per unit costs */
	unsigned long long blk_coef_sum[MPEG_TS_TYPE_NUM];
	unsigned long long blk_cnt_sum[MPEG_TS_TYPE_NUM];

	/* MPEG1/2: mb split, one row per picture type */
	unsigned long long mb12_phase_sum[MPEG_TS_TYPE_NUM][MPEG12_MB_PHASE_NUM];
	unsigned long long mb12_mark;	// ns, timestamp of the phase being timed
	int mb12_on;
	unsigned int mb12_n;
	unsigned int mb12_samp_cnt[MPEG_TS_TYPE_NUM], mb12_all_cnt[MPEG_TS_TYPE_NUM];

	/* MPEG1/2: block split inside 'blk', one row per picture type */
	unsigned long long blk12_phase_sum[MPEG_TS_TYPE_NUM][MPEG12_BLK_PHASE_NUM];
	unsigned long long blk12_mark;	// ns, timestamp of the phase being timed
	int blk12_on;
	unsigned int blk12_n;
	unsigned int blk12_samp_cnt[MPEG_TS_TYPE_NUM], blk12_all_cnt[MPEG_TS_TYPE_NUM];
	unsigned long long blk12_coef_sum[MPEG_TS_TYPE_NUM];	// DC + AC
	unsigned long long blk12_dc_cnt[MPEG_TS_TYPE_NUM];	// DC coefficients (intra blocks)

	/* sampling state: *_n counts macroblocks (the sample decision), *_on says
	 * the current one is sampled, *_samp_cnt are the sampled units (the
	 * divisors of the sums) and *_all_cnt every unit (to scale a per unit
	 * number back up to a per picture one) */
	unsigned int mb_n, parse_n, tab_n, blk_n;
	int mb_on, parse_on, tab_on;
	unsigned int mb_samp_cnt[MPEG_TS_TYPE_NUM], mb_all_cnt[MPEG_TS_TYPE_NUM];
	unsigned int parse_samp_cnt[MPEG_TS_TYPE_NUM], parse_all_cnt[MPEG_TS_TYPE_NUM];
	unsigned int tab_samp_cnt[MPEG_TS_TYPE_NUM], tab_all_cnt[MPEG_TS_TYPE_NUM];
	unsigned int blk_all_cnt[MPEG_TS_TYPE_NUM];
	unsigned long long ts_cost;	// ns per timestamp, measured by the summary
};

static inline const char *mpeg_ts_type_name(int type)
{
	static const char *names[MPEG_TS_TYPE_NUM] = { "I", "P", "B", "S" };

	return (type >= 0 && type < MPEG_TS_TYPE_NUM) ? names[type] : "?";
}

/* one line every MPEG_TS_PRINT_EVERY pictures, printed after post processing */
static inline void mpeg_ts_print(struct mpeg_time_stat *st, int type)
{
	printf("[mpeg_time] #%u %s: gap %llu, hdr %llu, mb %llu, drain %llu, save %llu, reg %llu, hw %llu, post %llu us\n",
	     st->frames, mpeg_ts_type_name(type),
	     st->last_gap, st->last_hdr, st->last_mb, st->last_drain,
	     st->last_save, st->last_reg, st->last_hw, st->last_post);
}

/*
 * Where the tail of the next picture starts: the last thing that had to finish
 * before it could begin.  A synchronous job ended inside its own picture, so the
 * anchor is its post end; an overlapped one ended inside the NEXT picture's
 * parse, so only its submit precedes that picture (anchoring on the post end
 * would run backwards).  Taken once by the next picture's book.
 */
static inline unsigned long long mpeg_ts_take_anchor(struct mpeg_time_stat *st)
{
	unsigned long long anchor = st->defer_submit ? st->defer_submit : st->last_post_end;

	st->defer_submit = 0;
	st->last_post_end = 0;

	return anchor;
}

/*
 * Book one closed picture.  The marks are passed in rather than read from the
 * stat struct: on the engine path the job is closed while the NEXT picture is
 * already being parsed, so those fields belong to that one by then.  The tail is
 * booked here too, and only here, because it needs the anchor above.
 *
 * overlapped = 1: the job ran during the next parse, so 'hw' is off the critical
 * path ('drain' is the window the wait happened in, 'wait' how much was spent
 * blocked) and this job's 'post' sits inside the next tail, not counted again.
 */
static inline void mpeg_ts_book(struct mpeg_time_stat *st,
				unsigned long long t_pic, unsigned long long t_parse,
				unsigned long long t_parse_done, unsigned long long t_slice,
				unsigned long long t_save, unsigned long long t0,
				unsigned long long t1, int type, int overlapped)
{
	unsigned long long anchor = mpeg_ts_take_anchor(st);

	if (type < 0 || type >= MPEG_TS_TYPE_NUM)
		type = MPEG_TS_OTHER;

	st->last_hdr = t_parse - t_pic;
	st->last_mb = t_parse_done - t_parse;
	st->last_drain = t_slice - t_parse_done;
	st->last_save = t_save - t_slice;
	st->last_reg = t0 - t_save;
	st->last_hw = t1 - t0;
	st->last_post = 0;		// set by mpeg_ts_post_done()
	st->last_gap = anchor ? t_pic - anchor : 0;

	st->hdr_sum += st->last_hdr;
	st->mb_sum += st->last_mb;
	st->drain_sum += st->last_drain;
	st->save_sum += st->last_save;
	st->reg_sum += st->last_reg;
	st->gap_sum += st->last_gap;
	st->sw_sum += st->last_hdr + st->last_mb + st->last_save + st->last_reg;
	st->tot_sum += st->last_gap + st->last_hdr + st->last_mb + st->last_drain +
		       st->last_save + st->last_reg;
	if (!overlapped)		// hidden jobs do not hold up the picture
		st->tot_sum += st->last_hw;
	st->sw_type[type] += st->last_hdr + st->last_mb + st->last_save + st->last_reg;
	if (overlapped) {
		/* a hidden job's window spans the next parse, so it is not engine
		 * time: its own bucket, and the engine time stays unmeasured */
		st->jobwin_sum += st->last_hw;
		st->jobwin_type[type] += st->last_hw;
		st->hidden_type[type]++;
		st->hidden_frames++;
	} else {
		st->hw_sum += st->last_hw;
		st->hw_type[type] += st->last_hw;
		st->hw_frames++;
	}
	st->type_frames[type]++;
	st->frames++;

	/* this job's own anchor, for the picture that follows it */
	st->defer_submit = overlapped ? t0 : 0;
	st->post_in_tot = overlapped ? 0 : 1;
	st->last_done = t1;
	st->last_type = type;
}

/* Synchronous submission (MPEG1/2, MPEG4 B pictures and software decode): the
 * marks of the picture being closed are still in the stat struct, and 'hw' is
 * on the critical path. */
static inline void mpeg_ts_hw_done(struct mpeg_time_stat *st, unsigned long long t0,
				   unsigned long long t1, int type)
{
	if (st->pic_start == 0 || st->parse_start == 0 ||
	    st->slice_entry == 0 || st->save_done == 0)
		return;			// incomplete picture, no submit happened

	mpeg_ts_book(st, st->pic_start, st->parse_start, st->slice_entry,
		     st->slice_entry, st->save_done, t0, t1, type, 0);

	st->pic_start = st->parse_start = st->parse_done = 0;
	st->slice_entry = st->save_done = 0;
}

/* Deferred submission: every mark is a snapshot taken at the submit, and the
 * wait happened during the parse now in flight.  overlapped = 0 when the job had
 * to be reaped synchronously after all (B pictures, no room for the copy),
 * which puts its 'hw' back on the critical path. */
static inline void mpeg_ts_job_done(struct mpeg_time_stat *st,
				    unsigned long long t_pic, unsigned long long t_parse,
				    unsigned long long t_parse_done, unsigned long long t_slice,
				    unsigned long long t_save, unsigned long long t0,
				    unsigned long long t1, int type, int overlapped)
{
	if (t_pic == 0 || t_parse == 0 || t_parse_done == 0 ||
	    t_slice == 0 || t_save == 0 || t0 == 0)
		return;			// incomplete job, no submit happened

	mpeg_ts_book(st, t_pic, t_parse, t_parse_done, t_slice, t_save, t0, t1,
		     type, overlapped);
}

/* submit returned: post processing done, this closes the picture measurement */
static inline void mpeg_ts_post_done(struct mpeg_time_stat *st)
{
	if (st->last_done == 0)
		return;

	st->last_post = mpeg_ts_us() - st->last_done;
	st->post_sum += st->last_post;
	/* on the overlapped path the post sits inside the booked drain window */
	if (st->post_in_tot)
		st->tot_sum += st->last_post;
	st->last_post_end = st->last_done + st->last_post;
	st->last_done = 0;

	if ((st->frames % MPEG_TS_PRINT_EVERY) == 0)
		mpeg_ts_print(st, st->last_type);
}

/* a sum that only covers the sampled units, scaled back to one picture */
static inline unsigned long long mpeg_ts_per_frame(unsigned long long sum,
						   unsigned int samp, unsigned int all,
						   unsigned int frames)
{
	if (!samp || !frames)
		return 0;
	return (sum / samp) * all / frames / 1000;	/* us */
}

static inline void mpeg_ts_summary(const char *codec, struct mpeg_time_stat *st)
{
	unsigned long long sw, total;
	int i;

	if (st->frames == 0) {
		loge("[mpeg_time] %s: no picture timed", codec);
		return;
	}

	st->ts_cost = mpeg_ts_cost_ns();
	printf("[mpeg_time] ruler: %llu ns per timestamp (MPEG_TS_CLK %d), one macroblock in %d timed\n",
	       st->ts_cost, MPEG_TS_CLK, MPEG_TS_SAMPLE_STEP);

	for (i = 0; i < MPEG_TS_TYPE_NUM; i++) {
		if (st->type_frames[i] == 0)
			continue;
		printf("[mpeg_time] %s %s: %u pictures, sw avg %llu us",
		       codec, mpeg_ts_type_name(i), st->type_frames[i],
		       st->sw_type[i] / st->type_frames[i]);
		if (st->type_frames[i] - st->hidden_type[i])
			printf(", hw avg %llu us (%u measured)",
			       st->hw_type[i] / (st->type_frames[i] - st->hidden_type[i]),
			       st->type_frames[i] - st->hidden_type[i]);
		if (st->hidden_type[i])
			printf(", job window avg %llu us (%u hidden)",
			       st->jobwin_type[i] / st->hidden_type[i], st->hidden_type[i]);
		printf("\n");
	}

	sw = st->sw_sum / st->frames;
	total = st->tot_sum / st->frames;
	printf("[mpeg_time] %s breakdown (avg of %u pictures, us / %% of frame):\n", codec, st->frames);
	printf("[mpeg_time]   gap  %8llu  %3llu%%\n", st->gap_sum / st->frames,
	       st->gap_sum * 100 / st->tot_sum);
	printf("[mpeg_time]   hdr  %8llu  %3llu%%\n", st->hdr_sum / st->frames,
	       st->hdr_sum * 100 / st->tot_sum);
	printf("[mpeg_time]   mb   %8llu  %3llu%%   <- slice/MB parse + table build\n",
	       st->mb_sum / st->frames, st->mb_sum * 100 / st->tot_sum);
	for (i = 0; i < MPEG_TS_TYPE_NUM; i++) {
		if (st->type_frames[i] == 0)
			continue;
		if (st->mb_phase_sum[i][MPEG_TS_MB_CLEAR] ||
		    st->mb_phase_sum[i][MPEG_TS_MB_PARSE] ||
		    st->mb_phase_sum[i][MPEG_TS_MB_TAB])
			printf("[mpeg_time]     mb split %s (per frame): clear %llu, parse %llu, table %llu us (%u/%u MB timed)\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->mb_phase_sum[i][MPEG_TS_MB_CLEAR], st->mb_samp_cnt[i], st->mb_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb_phase_sum[i][MPEG_TS_MB_PARSE], st->mb_samp_cnt[i], st->mb_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb_phase_sum[i][MPEG_TS_MB_TAB], st->mb_samp_cnt[i], st->mb_all_cnt[i], st->type_frames[i]),
			       st->mb_samp_cnt[i], st->mb_all_cnt[i]);
		if (st->tab_phase_sum[i][MPEG_TS_TAB_MBINFO] ||
		    st->tab_phase_sum[i][MPEG_TS_TAB_COEFFS] ||
		    st->tab_phase_sum[i][MPEG_TS_TAB_HEADER])
			printf("[mpeg_time]     table split %s (per frame): mbinfo %llu, coeffs %llu, header %llu us\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->tab_phase_sum[i][MPEG_TS_TAB_MBINFO], st->tab_samp_cnt[i], st->tab_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->tab_phase_sum[i][MPEG_TS_TAB_COEFFS], st->tab_samp_cnt[i], st->tab_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->tab_phase_sum[i][MPEG_TS_TAB_HEADER], st->tab_samp_cnt[i], st->tab_all_cnt[i], st->type_frames[i]));
		if (st->parse_phase_sum[i][MPEG_TS_PARSE_HDR] ||
		    st->parse_phase_sum[i][MPEG_TS_PARSE_MV] ||
		    st->parse_phase_sum[i][MPEG_TS_PARSE_MC] ||
		    st->parse_phase_sum[i][MPEG_TS_PARSE_BLK] ||
		    st->parse_phase_sum[i][MPEG_TS_PARSE_SKIP])
			printf("[mpeg_time]     parse split %s (per frame): hdr %llu, mv %llu, mc %llu, blk %llu, skip %llu, rest %llu us\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_HDR], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_MV], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_MC], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_BLK], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_SKIP], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->parse_phase_sum[i][MPEG_TS_PARSE_REST], st->parse_samp_cnt[i], st->parse_all_cnt[i], st->type_frames[i]));
		if (st->blk_phase_sum[i][MPEG_TS_BLK_VLD] ||
		    st->blk_phase_sum[i][MPEG_TS_BLK_PRED] ||
		    st->blk_phase_sum[i][MPEG_TS_BLK_SAVE]) {
			unsigned long long blk = st->blk_cnt_sum[i];
			unsigned long long coef = st->blk_coef_sum[i];

			printf("[mpeg_time]     blk split   %s (per frame): vld %llu, pred %llu, save %llu us (%llu/%u blocks timed)\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->blk_phase_sum[i][MPEG_TS_BLK_VLD], blk, st->blk_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->blk_phase_sum[i][MPEG_TS_BLK_PRED], blk, st->blk_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->blk_phase_sum[i][MPEG_TS_BLK_SAVE], blk, st->blk_all_cnt[i], st->type_frames[i]),
			       blk, st->blk_all_cnt[i]);
			if (blk)
				printf("[mpeg_time]       per block %s: vld %llu, pred %llu, save %llu ns, %.1f coef/block, %.1f ns/coef (%llu blocks, %llu coefs)\n",
				       mpeg_ts_type_name(i),
				       st->blk_phase_sum[i][MPEG_TS_BLK_VLD] / blk,
				       st->blk_phase_sum[i][MPEG_TS_BLK_PRED] / blk,
				       st->blk_phase_sum[i][MPEG_TS_BLK_SAVE] / blk,
				       (double)coef / blk,
				       coef ? (double)st->blk_phase_sum[i][MPEG_TS_BLK_VLD] / coef : 0.0,
				       blk, coef);
		}
		if (st->mb12_phase_sum[i][MPEG12_MB_ADDR] ||
		    st->mb12_phase_sum[i][MPEG12_MB_SKIP] ||
		    st->mb12_phase_sum[i][MPEG12_MB_HEADER] ||
		    st->mb12_phase_sum[i][MPEG12_MB_MV] ||
		    st->mb12_phase_sum[i][MPEG12_MB_TAB] ||
		    st->mb12_phase_sum[i][MPEG12_MB_BLK])
			printf("[mpeg_time]     mb split   %s (per frame): addr %llu, skip %llu, header %llu, mv %llu, table %llu, blk %llu, rest %llu us (%u/%u MB timed)\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_ADDR], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_SKIP], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_HEADER], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_MV], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_TAB], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_BLK], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->mb12_phase_sum[i][MPEG12_MB_REST], st->mb12_samp_cnt[i], st->mb12_all_cnt[i], st->type_frames[i]),
			       st->mb12_samp_cnt[i], st->mb12_all_cnt[i]);
		if (st->blk12_phase_sum[i][MPEG12_BLK_DC] ||
		    st->blk12_phase_sum[i][MPEG12_BLK_AC]) {
			unsigned long long blk = st->blk12_samp_cnt[i];
			unsigned long long coef = st->blk12_coef_sum[i];
			unsigned long long ac_coef = coef - st->blk12_dc_cnt[i];

			printf("[mpeg_time]     blk split   %s (per frame): dc %llu, ac %llu, rest %llu us (%u/%u blocks timed)\n",
			       mpeg_ts_type_name(i),
			       mpeg_ts_per_frame(st->blk12_phase_sum[i][MPEG12_BLK_DC], blk, st->blk12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->blk12_phase_sum[i][MPEG12_BLK_AC], blk, st->blk12_all_cnt[i], st->type_frames[i]),
			       mpeg_ts_per_frame(st->blk12_phase_sum[i][MPEG12_BLK_REST], blk, st->blk12_all_cnt[i], st->type_frames[i]),
			       st->blk12_samp_cnt[i], st->blk12_all_cnt[i]);
			if (blk)
				printf("[mpeg_time]       per block %s: dc %llu, ac %llu, rest %llu ns, %.1f coef/block, %.1f ns/coef (%llu blocks, %llu coefs)\n",
				       mpeg_ts_type_name(i),
				       st->blk12_phase_sum[i][MPEG12_BLK_DC] / blk,
				       st->blk12_phase_sum[i][MPEG12_BLK_AC] / blk,
				       st->blk12_phase_sum[i][MPEG12_BLK_REST] / blk,
				       (double)coef / blk,
				       ac_coef ? (double)st->blk12_phase_sum[i][MPEG12_BLK_AC] / ac_coef : 0.0,
				       blk, coef);
		}
	}
	printf("[mpeg_time]   drain %7llu  %3llu%%   <- deferred wait window (the job ran during the next parse)\n",
	       st->drain_sum / st->frames, st->drain_sum * 100 / st->tot_sum);
	printf("[mpeg_time]   save %8llu  %3llu%%   <- table sync (cache clean)\n",
	       st->save_sum / st->frames, st->save_sum * 100 / st->tot_sum);
	printf("[mpeg_time]   reg  %8llu  %3llu%%   <- register config\n",
	       st->reg_sum / st->frames, st->reg_sum * 100 / st->tot_sum);
	if (st->hw_frames)
		printf("[mpeg_time]   hw   %8llu  %3llu%%   <- VE engine, synchronous pictures only (%u of %u)\n",
		       st->hw_sum / st->hw_frames,
		       st->hw_sum / st->hw_frames * 100 / (st->tot_sum / st->frames),
		       st->hw_frames, st->frames);
	else
		printf("[mpeg_time]   hw     (none measured: every job was hidden)\n");
	if (st->hidden_frames)
		printf("[mpeg_time]   jobwin %6llu      <- kick->reap window of the %u hidden jobs; contains the NEXT\n"
		       "[mpeg_time]        %6s         picture's parse, so it is not engine time, and it is\n"
		       "[mpeg_time]        %6s         already off the critical path (see 'wait')\n",
		       st->jobwin_sum / st->hidden_frames, st->hidden_frames, "", "");
	printf("[mpeg_time]   wait %8llu  %3llu%%   <- blocked inside ve_wait()\n",
	       st->wait_sum / st->frames, st->wait_sum * 100 / st->tot_sum);
	printf("[mpeg_time]   post %8llu  %3llu%%   <- table memset / edge padding\n",
	       st->post_sum / st->frames, st->post_sum * 100 / st->tot_sum);
	printf("[mpeg_time] %s done: %u pictures, sw avg %llu us (%llu%%), frame avg %llu us\n",
	       codec, st->frames, sw, st->sw_sum * 100 / st->tot_sum, total);
}

/* the call sites below are unconditional, they vanish when the switch is 0 */
#define MPEG_TS_T0_DECL(t)		unsigned long long t = 0
#define MPEG_TS_ST(s)			(&(s)->tstat)
/*
 * Start a picture.  The tail (gap) is booked by mpeg_ts_book(), which owns the
 * anchor of the job just closed.
 */
#define MPEG_TS_BEGIN(st)		do { \
						(st)->pic_start = mpeg_ts_us(); \
						(st)->parse_start = 0; \
						(st)->parse_done = 0; \
						(st)->slice_entry = 0; \
						(st)->save_done = 0; \
						(st)->last_done = 0; \
						(st)->last_gap = 0; \
					} while (0)
#define MPEG_TS_PARSE_BEGIN(st)		do { (st)->parse_start = mpeg_ts_us(); } while (0)
#define MPEG_TS_PARSE_DONE(st)		do { (st)->parse_done = mpeg_ts_us(); } while (0)
#define MPEG_TS_SLICE_BEGIN(st)		do { (st)->slice_entry = mpeg_ts_us(); } while (0)
#define MPEG_TS_SAVE_DONE(st)		do { (st)->save_done = mpeg_ts_us(); } while (0)
#define MPEG_TS_SUBMIT(t)		do { t = mpeg_ts_us(); } while (0)
#define MPEG_TS_DONE(st, t, type)	do { mpeg_ts_hw_done(st, t, mpeg_ts_us(), type); } while (0)
/* snapshot the marks of the picture whose job is kicked: they are closed a
 * picture later, when the stat struct belongs to the next one.  The submit of
 * the previous job rides along - it is this picture's tail anchor. */
#define MPEG_TS_JOB_STASH(st, j)	do { \
						(j)->t_pic = (st)->pic_start; \
						(j)->t_parse = (st)->parse_start; \
						(j)->t_parse_done = (st)->parse_done; \
						(j)->t_slice = (st)->slice_entry; \
						(j)->t_save = (st)->save_done; \
					} while (0)
#define MPEG_TS_JOB_DONE(st, j)		do { \
						mpeg_ts_job_done(st, (j)->t_pic, (j)->t_parse, \
								 (j)->t_parse_done, (j)->t_slice, \
								 (j)->t_save, (j)->t_submit, \
								 mpeg_ts_us(), (j)->type, \
								 (j)->deferred); \
					} while (0)
/* around the ve_wait() ioctl: how long the thread really spent blocked */
#define MPEG_TS_WAIT_ACC(st, a, b)	do { (st)->wait_sum += (b) - (a); } while (0)
#define MPEG_TS_POST(st)		do { mpeg_ts_post_done(st); } while (0)
#define MPEG_TS_SUMMARY(codec, st)	mpeg_ts_summary(codec, st)

/*
 * MPEG4 mb split: SET_TYPE picks the row (per picture type), MB_T0 starts a
 * macroblock, MB_ACC(st, ph) books to ph and re-arms.  Call it on every path
 * so the three phases add up to the mb segment.
 */
#define MPEG_TS_SET_TYPE(st, t)		do { (st)->cur_type = (t); } while (0)
#define MPEG_TS_MB_T0(st)		do { \
						(st)->mb_all_cnt[(st)->cur_type]++; \
						(st)->mb_on = MPEG_TS_SAMPLED((st)->mb_n); \
						if ((st)->mb_on) { \
							(st)->mb_mark = mpeg_ts_ns(); \
							(st)->mb_samp_cnt[(st)->cur_type]++; \
						} \
					} while (0)
#define MPEG_TS_MB_ACC(st, ph)		do { \
						if ((st)->mb_on) { \
							unsigned long long __mb_t = mpeg_ts_ns(); \
							(st)->mb_phase_sum[(st)->cur_type][ph] += __mb_t - (st)->mb_mark; \
							(st)->mb_mark = __mb_t; \
						} \
					} while (0)

/* MPEG4 table split, same shape as MPEG_TS_MB_*; T0 at the descriptor build */
#define MPEG_TS_TAB_T0(st)		do { \
						(st)->tab_all_cnt[(st)->cur_type]++; \
						(st)->tab_on = MPEG_TS_SAMPLED((st)->tab_n); \
						if ((st)->tab_on) { \
							(st)->tab_mark = mpeg_ts_ns(); \
							(st)->tab_samp_cnt[(st)->cur_type]++; \
						} \
					} while (0)
#define MPEG_TS_TAB_ACC(st, ph)		do { \
						if ((st)->tab_on) { \
							unsigned long long __tab_t = mpeg_ts_ns(); \
							(st)->tab_phase_sum[(st)->cur_type][ph] += __tab_t - (st)->tab_mark; \
							(st)->tab_mark = __tab_t; \
						} \
					} while (0)

/*
 * Move the mark to now without counting a new unit.  The tab phases share one
 * chained mark, and the descriptor build is booked by a different call than the
 * phases that follow it: mp4_set_mb_info_early() books MBINFO, while the COEFFS
 * and HEADER accruals happen later in mp4_set_mb_info() with the whole block
 * loop in between.  Without this the first accrual there inherits that loop.
 */
#define MPEG_TS_TAB_REARM(st)		do { \
						if ((st)->tab_on) \
							(st)->tab_mark = mpeg_ts_ns(); \
					} while (0)

/* MPEG4 parse split, same shape; T0 at the macroblock parser entry, END books
 * the tail to MPEG_TS_PARSE_REST - call it on every exit, the early ones too */
#define MPEG_TS_PARSE_T0(st)		do { \
						(st)->parse_all_cnt[(st)->cur_type]++; \
						(st)->parse_on = MPEG_TS_SAMPLED((st)->parse_n); \
						if ((st)->parse_on) { \
							(st)->parse_mark = mpeg_ts_ns(); \
							(st)->parse_samp_cnt[(st)->cur_type]++; \
						} \
					} while (0)
#define MPEG_TS_PARSE_ACC(st, ph)	do { \
						if ((st)->parse_on) { \
							unsigned long long __p_t = mpeg_ts_ns(); \
							(st)->parse_phase_sum[(st)->cur_type][ph] += __p_t - (st)->parse_mark; \
							(st)->parse_mark = __p_t; \
						} \
					} while (0)
#define MPEG_TS_PARSE_END(st)		MPEG_TS_PARSE_ACC(st, MPEG_TS_PARSE_REST)

/*
 * MPEG4 block split: arm with BLK_T0 before the block loop, disarm with BLK_END
 * after, block_intra() / block_inter() book in between.  Paths that never arm
 * it (short video header, data partitioning) cost nothing and count nothing.
 */
#if MPEG_TS_BLK_SPLIT

#define MPEG_TS_BLK_T0(st)		do { \
						(st)->blk_on = MPEG_TS_SAMPLED((st)->blk_n); \
						if ((st)->blk_on) \
							(st)->blk_mark = mpeg_ts_ns(); \
					} while (0)
#define MPEG_TS_BLK_ACC(st, ph)		do { \
						if ((st)->blk_on) { \
							unsigned long long __b_t = mpeg_ts_ns(); \
							(st)->blk_phase_sum[(st)->cur_type][ph] += __b_t - (st)->blk_mark; \
							(st)->blk_mark = __b_t; \
						} \
					} while (0)
#define MPEG_TS_BLK_END(st)		do { (st)->blk_on = 0; } while (0)

/* work units of the blk split, booked by block_intra() / block_inter() */
#define MPEG_TS_BLK_COEF(st, n)		do { \
						if ((st)->blk_on) (st)->blk_coef_sum[(st)->cur_type] += (n); \
					} while (0)
#define MPEG_TS_BLK_CNT(st)		do { \
						(st)->blk_all_cnt[(st)->cur_type]++; \
						if ((st)->blk_on) (st)->blk_cnt_sum[(st)->cur_type]++; \
					} while (0)

/* intra block: nz_count books one DC on top of the loop events, but when the
 * DC sits in the coefficient stream (no intra DC VLC) the loop counted it */
#define MPEG_TS_BLK_COEF_INTRA(st, mp4_state, block_num)	do { \
						unsigned long long __c = (mp4_state)->nz_count[block_num]; \
						if (!(mp4_state)->hdr.use_intra_dc_vlc && \
						    !(mp4_state)->hdr.short_video_header) \
							__c--; \
						MPEG_TS_BLK_COEF(st, __c); \
					} while (0)

#else

#define MPEG_TS_BLK_T0(st)		do { } while (0)
#define MPEG_TS_BLK_ACC(st, ph)		do { } while (0)
#define MPEG_TS_BLK_END(st)		do { } while (0)
/* (void)(n) keeps the call site's local from becoming set-but-unused */
#define MPEG_TS_BLK_COEF(st, n)		do { (void)(n); } while (0)
#define MPEG_TS_BLK_CNT(st)		do { } while (0)
#define MPEG_TS_BLK_COEF_INTRA(st, mp4_state, block_num)	do { } while (0)

#endif	/* MPEG_TS_BLK_SPLIT */

/* MPEG1/2 mb split: T0 per MB, END books the rest (use on every exit) */
#define MPEG_TS_MB12_T0(st)		do { \
						(st)->mb12_all_cnt[(st)->cur_type]++; \
						(st)->mb12_on = MPEG_TS_SAMPLED((st)->mb12_n); \
						if ((st)->mb12_on) { \
							(st)->mb12_mark = mpeg_ts_ns(); \
							(st)->mb12_samp_cnt[(st)->cur_type]++; \
						} \
					} while (0)
#define MPEG_TS_MB12_ACC(st, ph)	do { \
						if ((st)->mb12_on) { \
							unsigned long long __m12_t = mpeg_ts_ns(); \
							(st)->mb12_phase_sum[(st)->cur_type][ph] += __m12_t - (st)->mb12_mark; \
							(st)->mb12_mark = __m12_t; \
						} \
					} while (0)
#define MPEG_TS_MB12_END(st)		MPEG_TS_MB12_ACC(st, MPEG12_MB_REST)

/* MPEG1/2 block split: T0 per coded block, COEF counts emitted coefficients */
#define MPEG_TS_BLK12_T0(st)		do { \
						(st)->blk12_all_cnt[(st)->cur_type]++; \
						(st)->blk12_on = MPEG_TS_SAMPLED((st)->blk12_n); \
						if ((st)->blk12_on) { \
							(st)->blk12_mark = mpeg_ts_ns(); \
							(st)->blk12_samp_cnt[(st)->cur_type]++; \
						} \
					} while (0)
#define MPEG_TS_BLK12_ACC(st, ph)	do { \
						if ((st)->blk12_on) { \
							unsigned long long __b12_t = mpeg_ts_ns(); \
							(st)->blk12_phase_sum[(st)->cur_type][ph] += __b12_t - (st)->blk12_mark; \
							(st)->blk12_mark = __b12_t; \
						} \
					} while (0)
#define MPEG_TS_BLK12_END(st)		do { \
						MPEG_TS_BLK12_ACC(st, MPEG12_BLK_REST); \
						(st)->blk12_on = 0; \
					} while (0)
#define MPEG_TS_BLK12_COEF(st, n)	do { \
						if ((st)->blk12_on) \
							(st)->blk12_coef_sum[(st)->cur_type] += (n); \
					} while (0)
#define MPEG_TS_BLK12_DC(st)		do { \
						if ((st)->blk12_on) \
							(st)->blk12_dc_cnt[(st)->cur_type]++; \
					} while (0)

#else	/* MPEG_DEC_TIME_STAT */

#define MPEG_TS_T0_DECL(t)
#define MPEG_TS_ST(s)			(0)
#define MPEG_TS_BEGIN(st)		do { } while (0)
#define MPEG_TS_PARSE_BEGIN(st)		do { } while (0)
#define MPEG_TS_PARSE_DONE(st)		do { } while (0)
#define MPEG_TS_SLICE_BEGIN(st)		do { } while (0)
#define MPEG_TS_SAVE_DONE(st)		do { } while (0)
#define MPEG_TS_SUBMIT(t)		do { } while (0)
#define MPEG_TS_DONE(st, t, type)	do { } while (0)
/* the marks and the wait stamp only exist when the switch is on, so the
 * arguments are dropped rather than cast to void */
#define MPEG_TS_JOB_STASH(st, j)	do { } while (0)
#define MPEG_TS_JOB_DONE(st, j)		do { } while (0)
#define MPEG_TS_WAIT_ACC(st, a, b)	do { } while (0)
#define MPEG_TS_POST(st)		do { } while (0)
#define MPEG_TS_SUMMARY(codec, st)	do { } while (0)
#define MPEG_TS_SET_TYPE(st, t)		do { } while (0)
#define MPEG_TS_MB_T0(st)		do { } while (0)
#define MPEG_TS_MB_ACC(st, ph)		do { } while (0)
#define MPEG_TS_TAB_T0(st)		do { } while (0)
#define MPEG_TS_TAB_ACC(st, ph)		do { } while (0)
#define MPEG_TS_TAB_REARM(st)		do { } while (0)
#define MPEG_TS_PARSE_T0(st)		do { } while (0)
#define MPEG_TS_PARSE_ACC(st, ph)	do { } while (0)
#define MPEG_TS_PARSE_END(st)		do { } while (0)
#define MPEG_TS_BLK_T0(st)		do { } while (0)
#define MPEG_TS_BLK_ACC(st, ph)		do { } while (0)
#define MPEG_TS_BLK_END(st)		do { } while (0)
/* (void)(n) keeps the call site's local from becoming set-but-unused; the
 * other two drop their arguments, 'st' does not exist when the switch is 0 */
#define MPEG_TS_BLK_COEF(st, n)		do { (void)(n); } while (0)
#define MPEG_TS_BLK_CNT(st)		do { } while (0)
#define MPEG_TS_BLK_COEF_INTRA(st, mp4_state, block_num)	do { } while (0)
#define MPEG_TS_MB12_T0(st)		do { } while (0)
#define MPEG_TS_MB12_ACC(st, ph)	do { } while (0)
#define MPEG_TS_MB12_END(st)		do { } while (0)
#define MPEG_TS_BLK12_T0(st)		do { } while (0)
#define MPEG_TS_BLK12_ACC(st, ph)	do { } while (0)
#define MPEG_TS_BLK12_END(st)		do { } while (0)
#define MPEG_TS_BLK12_COEF(st, n)	do { (void)(n); } while (0)
#define MPEG_TS_BLK12_DC(st)		do { } while (0)

#endif	/* MPEG_DEC_TIME_STAT */

/* picture type of the current picture, from the codec's own field */
#define MPEG_TS_TYPE_MPEG4_VOP(pred)	(((pred) >= 0 && (pred) <= 2) ? (pred) : MPEG_TS_OTHER)
#define MPEG_TS_TYPE_MPEG12_PIC(ctype)	(((ctype) >= 1 && (ctype) <= 3) ? (ctype) - 1 : MPEG_TS_OTHER)

#endif /* _MPEG_TIME_STAT_H_ */
