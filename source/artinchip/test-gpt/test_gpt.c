// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zrq <ruqi.zheng@artinchip.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <math.h>
#include <sched.h>

#define DEFAULT_ITERATIONS	200
#define WARMUP_ITERATIONS	10

/* Machine-readable output mode (for itest_gpt.sh) */
static int quiet;
#define NS_PER_US		1000L
#define NS_PER_MS		1000000L
#define NS_PER_SEC		1000000000L

struct sample {
	long requested_ns;	/* requested sleep duration */
	long actual_ns;		/* actual elapsed time */
	long error_ns;		/* error = actual - requested */
};

struct stats {
	long min_ns;
	long max_ns;
	double mean_ns;
	double stddev_ns;
	long p50_ns;		/* median */
	long p95_ns;		/* 95th percentile */
	long p99_ns;		/* 99th percentile */
	int late_count;		/* count of errors exceeding 10% of request */
	int missed_count;	/* count of errors exceeding 2x request */
};

static void die(const char *msg)
{
	perror(msg);
	exit(1);
}

static int cmp_long(const void *a, const void *b)
{
	long va = *(const long *)a;
	long vb = *(const long *)b;
	return (va > vb) - (va < vb);
}

/* Return actual sleep duration in nanoseconds */
static long timed_sleep_ns(long ns)
{
	struct timespec req, start, end;

	clock_gettime(CLOCK_MONOTONIC, &start);

	req.tv_sec  = ns / NS_PER_SEC;
	req.tv_nsec = ns % NS_PER_SEC;
	clock_nanosleep(CLOCK_MONOTONIC, 0, &req, NULL);

	clock_gettime(CLOCK_MONOTONIC, &end);

	return (end.tv_sec - start.tv_sec) * NS_PER_SEC +
	       (end.tv_nsec - start.tv_nsec);
}

static void compute_stats(struct stats *st, long *errors, int n)
{
	int i;
	double sum = 0.0, sum_sq = 0.0;

	if (n <= 0) {
		memset(st, 0, sizeof(*st));
		return;
	}

	/* Sort for percentile calculation */
	qsort(errors, n, sizeof(long), cmp_long);

	st->min_ns = errors[0];
	st->max_ns = errors[n - 1];

	for (i = 0; i < n; i++) {
		sum += (double)errors[i];
		sum_sq += (double)errors[i] * (double)errors[i];
	}
	st->mean_ns = sum / n;
	st->stddev_ns = sqrt(sum_sq / n - st->mean_ns * st->mean_ns);
	st->p50_ns = errors[n / 2];
	st->p95_ns = errors[(int)(n * 0.95)];
	st->p99_ns = errors[(int)(n * 0.99)];
}

/* Measure precision for a specific duration */
static void test_duration(const char *label, long request_ns, int iterations)
{
	struct sample *samples;
	long *errors;
	struct stats st = {0};
	int i;
	long total_err = 0;

	samples = calloc(iterations, sizeof(*samples));
	errors = calloc(iterations, sizeof(*errors));
	if (!samples || !errors)
		die("calloc");

	if (!quiet) {
		printf("\n");
		printf("══════════════════════════════════════════════════════\n");
		printf("  Test: %s (request %ld us)\n", label, request_ns / NS_PER_US);
		printf("  Iterations: %d\n", iterations);
		printf("══════════════════════════════════════════════════════\n");
	}

	/* Warmup */
	for (i = 0; i < WARMUP_ITERATIONS; i++)
		timed_sleep_ns(request_ns);

	/* Measurement loop */
	for (i = 0; i < iterations; i++) {
		samples[i].requested_ns = request_ns;
		samples[i].actual_ns = timed_sleep_ns(request_ns);
		samples[i].error_ns = samples[i].actual_ns - request_ns;
		errors[i] = samples[i].error_ns;
		total_err += labs(samples[i].error_ns);
	}

	compute_stats(&st, errors, iterations);

	/* Count late and missed events */
	st.late_count = 0;
	st.missed_count = 0;
	for (i = 0; i < iterations; i++) {
		long threshold = request_ns / 10; /* > 10% of request = late */
		if (threshold < 10000) threshold = 10000; /* floor at 10us */
		if (samples[i].error_ns > threshold)
			st.late_count++;
		if (samples[i].error_ns > request_ns)
			st.missed_count++;
	}

	if (quiet) {
		/* Machine-readable summary for itest_gpt.sh:
		 * SUMMARY <dur_us> <min_ns> <max_ns> <mean_ns> <stddev_ns>
		 *         <p99_ns> <missed> <total> <late>
		 */
		printf("SUMMARY %ld %+ld %+ld %.0f %.0f %+ld %d %d %d\n",
		       request_ns / NS_PER_US,
		       st.min_ns, st.max_ns, st.mean_ns, st.stddev_ns,
		       st.p99_ns, st.missed_count, iterations, st.late_count);
	} else {
		printf("  ┌─────────────────────────────────────────────────┐\n");
		printf("  │  Min:       %+8ld ns  (%+7.2f us)                │\n",
		       st.min_ns, st.min_ns / 1000.0);
		printf("  │  Max:       %+8ld ns  (%+7.2f us)                │\n",
		       st.max_ns, st.max_ns / 1000.0);
		printf("  │  Mean:      %+8.0f ns  (%+7.2f us)               │\n",
		       st.mean_ns, st.mean_ns / 1000.0);
		printf("  │  StdDev:    %8.0f ns  (%7.2f us)                │\n",
		       st.stddev_ns, st.stddev_ns / 1000.0);
		printf("  │  P50:       %+8ld ns  (%+7.2f us)                │\n",
		       st.p50_ns, st.p50_ns / 1000.0);
		printf("  │  P95:       %+8ld ns  (%+7.2f us)                │\n",
		       st.p95_ns, st.p95_ns / 1000.0);
		printf("  │  P99:       %+8ld ns  (%+7.2f us)                │\n",
		       st.p99_ns, st.p99_ns / 1000.0);
		printf("  │  Rel.Err:   %.2f%% (mean |error| / request)       │\n",
		       100.0 * total_err / (iterations * request_ns));
		printf("  │  Late>10%%:  %d / %d                              │\n",
		       st.late_count, iterations);
		printf("  │  Missed:    %d / %d                              │\n",
		       st.missed_count, iterations);
		printf("  └─────────────────────────────────────────────────┘\n");
	}

	free(samples);
	free(errors);
}

/* Measure clock_gettime overhead (baseline) */
static void measure_overhead(void)
{
	struct timespec t1, t2;
	long total_ns;
	int i, n = 10000;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	for (i = 0; i < n; i++)
		clock_gettime(CLOCK_MONOTONIC, &t2);
	/* Use last read for total elapsed */
	total_ns = (t2.tv_sec - t1.tv_sec) * NS_PER_SEC +
		   (t2.tv_nsec - t1.tv_nsec);

	if (quiet) {
		printf("GETTIME %.0f\n", total_ns / (double)n);
		return;
	}

	printf("\n");
	printf("──────────────────────────────────────────────────────\n");
	printf("  clock_gettime() overhead (10000 consecutive calls):\n");
	printf("  Total: %ld ns,  per call: %ld ns\n",
	       total_ns, total_ns / n);
	printf("──────────────────────────────────────────────────────\n");
}

static void usage(const char *prog)
{
	fprintf(stderr, "Usage: %s [options]\n", prog);
	fprintf(stderr, "  -n N    iterations (default %d)\n", DEFAULT_ITERATIONS);
	fprintf(stderr, "  -d N    single duration in us (may be repeated)\n");
	fprintf(stderr, "          default: 10, 50, 100, 500, 1000, 10000, 100000 us\n");
	fprintf(stderr, "  -r      use real-time scheduling (SCHED_FIFO)\n");
	fprintf(stderr, "  -q      quiet mode: machine-readable output for scripts\n");
	exit(1);
}

int main(int argc, char **argv)
{
	int iterations = DEFAULT_ITERATIONS;
	int realtime = 0;
	long custom_durations[32];
	int n_durations = 0;
	long *durations;
	int i, opt;

	/* Default test points covering GPT's typical range */
	long default_durations[] = {
		10 * NS_PER_US,		/* 10us - near min_delta */
		50 * NS_PER_US,		/* 50us */
		100 * NS_PER_US,	/* 100us */
		500 * NS_PER_US,	/* 500us */
		1 * NS_PER_MS,		/* 1ms - one jiffy at HZ=1000 */
		10 * NS_PER_MS,		/* 10ms */
		100 * NS_PER_MS,	/* 100ms */
	};

	while ((opt = getopt(argc, argv, "n:d:rqh")) != -1) {
		switch (opt) {
		case 'n':
			iterations = atoi(optarg);
			if (iterations <= 0)
				usage(argv[0]);
			break;
		case 'd':
			if (n_durations >= 32)
				usage(argv[0]);
			custom_durations[n_durations++] =
				atol(optarg) * NS_PER_US;
			break;
		case 'r':
			realtime = 1;
			break;
		case 'q':
			quiet = 1;
			break;
		case 'h':
		default:
			usage(argv[0]);
		}
	}

	if (realtime) {
		struct sched_param param = { .sched_priority = 50 };
		if (sched_setscheduler(0, SCHED_FIFO, &param) < 0)
			perror("sched_setscheduler (continuing anyway)");
		else
			printf("Switched to SCHED_FIFO real-time scheduling\n");
	}

	if (quiet) {
		FILE *f = fopen("/sys/devices/system/clockevents/"
				"clockevent0/current_device", "r");
		char dev[64] = "unknown\n";

		if (f) {
			/* Keep the default "unknown" on read failure */
			fgets(dev, sizeof(dev), f);
			fclose(f);
		}
		printf("DEVICE %s", dev);
	} else {
		printf("GPT Timer Precision Test\n");
		printf("Active clockevent: ");
		fflush(stdout);
		system("cat /sys/devices/system/clockevents/clockevent0/current_device 2>/dev/null || echo unknown");
	}

	measure_overhead();

	if (n_durations > 0) {
		durations = custom_durations;
	} else {
		durations = default_durations;
		n_durations = sizeof(default_durations) / sizeof(default_durations[0]);
	}

	for (i = 0; i < n_durations; i++)
		test_duration("clock_nanosleep", durations[i], iterations);

	if (!quiet) {
		printf("\n========================== Test Complete ==========================\n");
		printf("How to interpret:\n");
		printf("  Mean error ~tens of us:  Normal, includes scheduler + ISR latency\n");
		printf("  StdDev < 5%% of request:  GPT precision is good\n");
		printf("  Missed > 0:              GPT dropped an event -- possible hw bug\n");
		printf("  Late>10%% > 5%%:          Possible IRQ latency issue (check PLIC)\n");
	}

	return 0;
}
