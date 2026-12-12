/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#define _GNU_SOURCE

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sched.h>
#include <signal.h>
#include <getopt.h>
#include <sys/stat.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_server.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Server Main Entry Point
 *
 * Standalone server executable for handling display composition
 * requests from multiple clients via Unix Domain Socket.
 */

static struct mpp_disp_server g_server;

/**
 * _signal_handler - Handle termination signals
 * @signum: Signal number
 */
static void _signal_handler(int signum)
{
	DISP_INFO("Received signal %d, stopping server...\n", signum);
	mpp_disp_server_stop(&g_server);
}

/**
 * _setup_signal_handlers - Register signal handlers
 */
static void _setup_signal_handlers(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = _signal_handler;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;

	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
}

/**
 * _bind_cpu - Pin the current process to a single CPU
 * @cpu: CPU number, or a negative value to keep the default affinity
 *
 * The affinity mask is inherited by threads created afterwards. A failure
 * is not fatal: the server still works wherever the scheduler places it.
 */
static int _bind_cpu(int cpu)
{
	cpu_set_t set;

	if (cpu < 0)
		return 0;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);

	if (sched_setaffinity(0, sizeof(set), &set) < 0) {
		DISP_WARN("Failed to bind to CPU%d: %s, stay on all CPUs\n",
			  cpu, strerror(errno));
		return -errno;
	}

	DISP_INFO("Bound to CPU%d\n", cpu);
	return 0;
}

/**
 * _set_rt_priority - Switch to SCHED_FIFO with the given priority
 * @prio: real-time priority 1-99, or 0 to keep SCHED_OTHER
 *
 * A failure is not fatal: the server still works under SCHED_OTHER.
 */
static int _set_rt_priority(int prio)
{
	struct sched_param sp;

	if (prio <= 0)
		return 0;

	memset(&sp, 0, sizeof(sp));
	sp.sched_priority = prio;

	if (sched_setscheduler(0, SCHED_FIFO, &sp) < 0) {
		DISP_WARN("Failed to set SCHED_FIFO prio %d: %s, stay SCHED_OTHER\n",
			  prio, strerror(errno));
		return -errno;
	}

	DISP_INFO("Scheduling policy: SCHED_FIFO prio %d\n", prio);
	return 0;
}

/**
 * _print_usage - Print usage information
 * @prog_name: Program name
 */
static void _print_usage(const char *prog_name)
{
	printf("Usage: %s [OPTIONS]\n", prog_name);
	printf("\nOptions:\n");
	printf("  -s, --socket PATH    Unix socket path (default: %s)\n",
	       MPP_DISP_DEFAULT_SOCK_PATH);
	printf("  -d, --drm-node PATH  DRM device node (default: %s)\n",
	       MPP_DISP_DEFAULT_DRM_NODE);
	printf("  -c, --cpu N          Run on CPU N (default: no affinity)\n");
	printf("  -r, --rt-prio N      SCHED_FIFO priority 1-99 (default: off)\n");
	printf("  -h, --help           Show this help message\n");
	printf("\nDescription:\n");
	printf("  MPP Display IPC Server - Handles display composition requests\n");
	printf("  from multiple clients and commits to DRM at VSYNC.\n");
}

int main(int argc, char *argv[])
{
	const char *socket_path = MPP_DISP_DEFAULT_SOCK_PATH;
	const char *drm_node = NULL;
	int cpu = -1;
	int rt_prio = 0;
	int ret;

	/* Parse command line arguments */
	while (1) {
		static struct option long_options[] = {
			{"socket",   required_argument, 0, 's'},
			{"drm-node", required_argument, 0, 'd'},
			{"cpu",      required_argument, 0, 'c'},
			{"rt-prio",  required_argument, 0, 'r'},
			{"help",     no_argument,       0, 'h'},
			{0, 0, 0, 0}
		};

		int opt = getopt_long(argc, argv, "s:d:c:r:h", long_options, NULL);
		if (opt == -1)
			break;

		switch (opt) {
		case 's':
			socket_path = optarg;
			break;
		case 'd':
			drm_node = optarg;
			break;
		case 'c': {
			char *end;
			long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
			long val = strtol(optarg, &end, 10);

			if (ncpu < 1)
				ncpu = 1;
			if (end == optarg || *end || val < 0 || val >= ncpu) {
				DISP_ERR("Invalid CPU %s (expected 0-%ld)\n",
					 optarg, ncpu - 1);
				return 1;
			}
			cpu = (int)val;
			break;
		}
		case 'r': {
			char *end;
			long val = strtol(optarg, &end, 10);

			if (end == optarg || *end || val < 0 || val > 99) {
				DISP_ERR("Invalid RT priority %s (expected 0-99)\n",
					 optarg);
				return 1;
			}
			rt_prio = (int)val;
			break;
		}
		case 'h':
			_print_usage(argv[0]);
			return 0;
		default:
			_print_usage(argv[0]);
			return 1;
		}
	}

	DISP_INFO("MPP Display IPC Server starting: socket=%s, drm=%s\n",
		 socket_path, drm_node ? drm_node : MPP_DISP_DEFAULT_DRM_NODE);

	/* Setup signal handlers */
	_setup_signal_handlers();

	/* Pin the process before any thread is created, so they inherit it */
	(void)_bind_cpu(cpu);

	/* Bound the wakeup latency without relying on an external chrt */
	(void)_set_rt_priority(rt_prio);

	/* Initialize server */
	ret = mpp_disp_server_init(&g_server, socket_path, drm_node);
	if (ret < 0) {
		DISP_ERR("Failed to initialize server: %d\n", ret);
		return EXIT_FAILURE;
	}

	/* Run server main loop */
	ret = mpp_disp_server_run(&g_server);
	if (ret < 0) {
		DISP_ERR("Server run failed: %d\n", ret);
	}

	mpp_disp_server_cleanup(&g_server, socket_path);
	return ret < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
