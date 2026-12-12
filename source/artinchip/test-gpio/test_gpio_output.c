// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2022-2026 ArtInChip Technology Co., Ltd.
 */
/*
 * This sample code sets one gpio pin as output,
 * flip the output level every second.
 */
#include <stdio.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <getopt.h>
#include <signal.h>

volatile int gpio_abort = 0;

void print_usage(void)
{
	fprintf(stderr, "Usage: test_gpio_output [--pull up|down|disable] <GPIO_NAME> <LINE_OFFSET> <OUTPUT_LEVEL>\n"
		"    Example:\n"
		"    test_gpio_output gpiochip3 6 flipped\n"
		"    test_gpio_output gpiochip3 6 high\n"
		"    test_gpio_output gpiochip3 6 low\n"
		"    test_gpio_output --pull up gpiochip3 6 high\n"
		"    test_gpio_output gpiochip3 6 high --pull up\n");
}

#define OPT_PULL	1000

static const struct option long_options[] = {
	{ "pull", required_argument, NULL, OPT_PULL },
	{ NULL, 0, NULL, 0 },
};

static unsigned long parse_pull(const char *name)
{
	if (!strncmp(name, "up", sizeof("up")))
		return GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
	if (!strncmp(name, "down", sizeof("down")))
		return GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN;
	if (!strncmp(name, "disable", sizeof("disable")))
		return GPIO_V2_LINE_FLAG_BIAS_DISABLED;

	return 0;
}

void signal_handler(int sig)
{
	printf("test_gpio_output aborted by signal %s...\n", strsignal(sig));
	gpio_abort = 1;
}

int main(int argc, char *argv[])
{
	int gfd, lfd = -1, ret = 0, offset, c;
	struct gpio_v2_line_request req;
	struct gpio_v2_line_values value;
	const char *device_name, *level, *pull_name = NULL;
	char gpio_dev[20];
	unsigned long pull_flags = 0;

	while ((c = getopt_long(argc, argv, "", long_options, NULL)) != -1) {
		switch (c) {
		case OPT_PULL:
			pull_flags = parse_pull(optarg);
			if (!pull_flags) {
				fprintf(stderr, "Invalid pull setting '%s'\n", optarg);
				exit(-1);
			}
			pull_name = optarg;
			break;
		default:
			print_usage();
			exit(-1);
		}
	}

	if (argc - optind != 3) {
		print_usage();
		exit(-1);
	}

	device_name = argv[optind];
	offset = (int)strtoul(argv[optind + 1], NULL, 10);
	level = argv[optind + 2];
	memset(&req, 0, sizeof(req));
	/* Configure output mode and optional pull-up/down */
	req.config.flags |= GPIO_V2_LINE_FLAG_OUTPUT | pull_flags;
	snprintf(gpio_dev, 20, "/dev/%s", device_name);
	/* open GPIO group device, get the fd */
	gfd = open(gpio_dev, 0);
	if (gfd == -1) {
		ret = -errno;
		fprintf(stderr, "Failed to open %s, %s\n",
			gpio_dev, strerror(errno));
		return ret;
	}

	/* line offset in requested GPIO group */
	req.offsets[0] = offset;
	/* just request one line */
	req.num_lines = 1;
	snprintf(req.consumer, sizeof(req.consumer), "%s", "gpio output pin");

	ret = ioctl(gfd, GPIO_V2_GET_LINE_IOCTL, &req);
	if (ret == -1) {
		ret = -errno;
		fprintf(stderr, "Failed to issue %s (%d), %s\n",
			"GPIO_GET_LINE_IOCTL", ret, strerror(errno));
		goto __exit_device_close;
	} else {
		/* request line success, get the gpio line fd */
		lfd = req.fd;
	}

	/* a bitmap identifying the lines to get or set */
	value.mask = 1;
	/* a bitmap containing the value of the lines */

	signal(SIGINT, signal_handler);
	signal(SIGTERM, signal_handler);
	signal(SIGABRT, signal_handler);

	if (pull_name)
		printf("Pull: %s\n", pull_name);

	if (!strncmp(level, "flipped", sizeof("flipped"))) {
		value.bits = 1;
		gpio_abort = 0;
		printf("%s line %d output level will be flipped every second...\n",
	       device_name, offset);
		while (!gpio_abort) {
			ret = ioctl(lfd, GPIO_V2_LINE_SET_VALUES_IOCTL, &value);
			if (ret == -1) {
				ret = -errno;
				fprintf(stderr, "Failed to issue %s (%d), %s\n",
					"GPIOHANDLE_SET_LINE_VALUES_IOCTL", ret,
					strerror(errno));
				break;
			}
			value.bits ^= 1;
			sleep(1);
		}
	} else if (!strncmp(level, "high", sizeof("high"))) {
		value.bits = 1;
		printf("%s line %d output level will be high\n", device_name, offset);
		ret = ioctl(lfd, GPIO_V2_LINE_SET_VALUES_IOCTL, &value);
		if (ret == -1) {
			ret = -errno;
			fprintf(stderr, "Failed to issue %s (%d), %s\n",
				"GPIOHANDLE_SET_LINE_VALUES_IOCTL", ret,
				strerror(errno));
		}
	} else if (!strncmp(level, "low", sizeof("low"))) {
		value.bits = 0;
		printf("%s line %d output level will be low\n", device_name, offset);
		ret = ioctl(lfd, GPIO_V2_LINE_SET_VALUES_IOCTL, &value);
		if (ret == -1) {
			ret = -errno;
			fprintf(stderr, "Failed to issue %s (%d), %s\n",
				"GPIOHANDLE_SET_LINE_VALUES_IOCTL", ret,
				strerror(errno));
		}
	} else {
		fprintf(stderr, "Invalid output level '%s'\n", level);
		ret = -EINVAL;
	}

	if (close(lfd) == -1)
		perror("Failed to close line file");
__exit_device_close:
	if (close(gfd))
		perror("Failed to close GPIO group file");

	return ret;
}
