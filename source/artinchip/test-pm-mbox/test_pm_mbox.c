/*
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  dwj <weijie.ding@artinchip.com>
 */

#include <stdlib.h>
#include <unistd.h>
#include <getopt.h>
#include <string.h>
#include <stdio.h>
#include <netinet/in.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include <sys/time.h>
#include <pthread.h>
#include <linux/rpmsg_aic.h>
#include <artinchip/sample_base.h>

static const char sopts[] = "ilnqdt:ah";
static const struct option lopts[] = {
	{"idle",	no_argument,		NULL, 'i'},
	{"light",	no_argument,		NULL, 'l'},
	{"normal",	no_argument,		NULL, 'n'},
	{"query",	no_argument,		NULL, 'q'},
	{"deep",	no_argument,		NULL, 'd'},
	{"times",	required_argument,	NULL, 't'},
	{"alarm",	no_argument,		NULL, 'a'},
	{"help",	no_argument,		NULL, 'h'},
	{0, 0, 0, 0}
};

/* Indexed by RPMSG_PM_MODE_*; entry 0 is the one that is never asked for. */
static const char *mode_names[] = {
	"none",
	"idle",
	"light_sleep",
	"normal_sleep",
	"deep_sleep"
};

/* Forward declarations for helpers used before their definition. */
static int rpmsg_cmd(struct aic_rpmsg *msg, int reply_len);
static int usage(char *program);

/* Test configuration populated from command-line arguments. */
struct test_config {
	unsigned int sleep_mode;
	unsigned int max_count;
	int query_only;
	int wake_by_alarm;
};

/*
 * Parse command-line arguments into cfg.
 * Returns 0 to continue, 1 if usage was printed (caller should exit 0),
 * or -1 on error.
 */
static int parse_args(int argc, char **argv, struct test_config *cfg)
{
	int c;

	while ((c = getopt_long(argc, argv, sopts, lopts, NULL)) != -1) {
		switch (c) {
		case 'i':
			cfg->sleep_mode = RPMSG_PM_MODE_IDLE;
			break;
		case 'l':
			cfg->sleep_mode = RPMSG_PM_MODE_LIGHT;
			break;
		case 'n':
			cfg->sleep_mode = RPMSG_PM_MODE_NORMAL;
			break;
		case 'd':
			cfg->sleep_mode = RPMSG_PM_MODE_DEEP;
			break;
		case 'q':
			cfg->query_only = 1;
			break;
		case 't':
			cfg->max_count = atoi(optarg);
			break;
		case 'a':
			cfg->wake_by_alarm = 1;
			break;
		case 'h':
			usage(argv[0]);
			return 1;
		default:
			usage(argv[0]);
			return -1;
		}
	}
	return 0;
}

/*
 * Query RTSS for the bitmap of supported sleep modes.
 * Prints the supported modes and stores the bitmap in *supported.
 * Returns 0 on success, -1 on failure.
 */
static int query_supported_modes(struct aic_rpmsg *msg, unsigned int *supported)
{
	int m;

	msg->cmd = RPMSG_CMD_QUERY_SLEEP;
	if (rpmsg_cmd(msg, AIC_RPMSG_REAL_SIZE(1)) != AIC_RPMSG_REAL_SIZE(1) ||
	    msg->cmd != RPMSG_CMD_SLEEP_MODES) {
		ERR("Failed to query the sleep modes from rtss\n");
		return -1;
	}
	*supported = msg->data[0];

	printf("RT supports: ");
	for (m = 0; m < RPMSG_PM_MODE_MAX; m++) {
		if (*supported & RPMSG_PM_MODE_BIT(m))
			printf("%s ", mode_names[m]);
	}
	printf("\n");
	return 0;
}

/*
 * Resolve the sleep mode to actually enter. If the requested mode is not
 * supported, fall back to the deepest supported one.
 * Returns the resolved mode, or RPMSG_PM_MODE_NONE if nothing is supported.
 */
static unsigned int resolve_sleep_mode(unsigned int requested,
				       unsigned int supported)
{
	unsigned int mode = requested;

	while (!(supported & RPMSG_PM_MODE_BIT(mode))) {
		if (mode == RPMSG_PM_MODE_IDLE) {
			ERR("rtss supports no sleep mode at all\n");
			return RPMSG_PM_MODE_NONE;
		}
		mode--;
	}
	if (mode != requested)
		printf("RT does not support %s, falling back to %s\n",
		       mode_names[requested], mode_names[mode]);
	printf("Entering %s\n", mode_names[mode]);
	return mode;
}

/*
 * Run the sleep/wake test loop.
 * Returns 0 if all rounds passed, -1 on fatal error.
 */
static int run_sleep_test(unsigned int enter_mode, unsigned int max_count,
			  struct aic_rpmsg *msg, int wake_by_alarm)
{
	unsigned int count = 0, failed = 0;

	if (max_count > 0)
		printf("Test count: %u\n", max_count);

	do {
		sleep(2);
		printf("\n\n===== start test: %u =====\n", count + 1);

		msg->cmd = RPMSG_CMD_DEF('r', enter_mode);
		if (rpmsg_cmd(msg, sizeof(struct aic_rpmsg)) !=
		    (int)sizeof(struct aic_rpmsg)) {
			ERR("Failed to read the answer from rtss\n");
			return -1;
		}

		if (msg->cmd == RPMSG_CMD_NACK) {
			ERR("rtss refused %s\n", mode_names[enter_mode]);
			failed++;
		} else if (msg->cmd != RPMSG_CMD_ACK) {
			ERR("Comunication error rtss!\n");
			return -1;
		} else {
			if (wake_by_alarm)
				system("rtcwake -s 10 -m mem");
			else
				system("echo mem > /sys/power/state");
			printf("===== APSS resumed =====\n");
		}

		count++;
	} while (!max_count || count < max_count);

	printf("Total tests completed: %u\n", count);
	if (failed) {
		printf("Rounds refused by rtss: %u\n", failed);
		return -1;
	}
	return 0;
}

/*
 * Send one command to rtss and wait for the answer, which lands back in the
 * same buffer. Returns the answer length, or -1.
 */
static int rpmsg_cmd(struct aic_rpmsg *msg, int reply_len)
{
	int fd, ret;

	fd = open("/dev/rpmsg0", O_RDWR);
	if (fd < 0) {
		ERR("failed to open /dev/rpmsg0\n");
		return -1;
	}

	ret = write(fd, msg, sizeof(struct aic_rpmsg));
	if (ret < 0)
		ERR("Failed to send cmd 0x%x to rtss\n", msg->cmd);
	else
		ret = read(fd, msg, reply_len);

	close(fd);
	return ret;
}

static int usage(char *program)
{
	printf("Usage: %s [options]\n", program);
	printf("  -i, --idle     \tTest idle/wakeup flow\n");
	printf("  -l, --light    \tTest light sleep/wakeup flow\n");
	printf("  -n, --normal   \tTest normal sleep/wakeup flow (default)\n");
	printf("  -d, --deep     \tTest deep sleep/wakeup flow\n");
	printf("  -q, --query    \tQuery the sleep modes rtss supports, then exit\n");
	printf("  -t, --times <N>\tNumber of test iterations (0 = forever)\n");
	printf("  -a, --alarm    \tArm an RTC alarm to wake up (default: press the RTC_IO1 key)\n");
	printf("  -h, --help     \tShow this help message\n");
	printf("\nExamples:\n");
	printf("  %s -q            # query the supported sleep modes\n", program);
	printf("  %s -i            # idle\n", program);
	printf("  %s -l            # light sleep\n", program);
	printf("  %s -n            # normal sleep (default)\n", program);
	printf("  %s -d            # deep sleep\n", program);
	printf("  %s -d -t 10      # deep sleep, 10 iterations\n", program);
	printf("  %s -d -a -t 10   # deep sleep, woken by an RTC alarm\n", program);
	return 0;
}

int main(int argc, char **argv)
{
	char buf[64];
	int ret;
	unsigned int supported, enter_mode;
	struct aic_rpmsg *msg = (struct aic_rpmsg *)buf;
	struct test_config cfg = {
		.sleep_mode = RPMSG_PM_MODE_NORMAL,
		.max_count  = 0,
		.query_only = 0,
		.wake_by_alarm = 0,
	};


	/* 1. Parse command line */
	ret = parse_args(argc, argv, &cfg);
	if (ret > 0)
		return 0;
	if (ret < 0)
		return -1;

	/* 2. Query supported sleep modes from RTSS */
	memset(buf, 0, sizeof(buf));
	if (query_supported_modes(msg, &supported) < 0)
		return -1;
	if (cfg.query_only)
		return 0;

	/* 3. Resolve the mode to actually enter */
	enter_mode = resolve_sleep_mode(cfg.sleep_mode, supported);
	if (enter_mode == RPMSG_PM_MODE_NONE)
		return -1;

	/* 4. Run the test loop */
	return run_sleep_test(enter_mode, cfg.max_count, msg, cfg.wake_by_alarm);
}
