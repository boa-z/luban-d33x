/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_PRINT_H__
#define __MPP_DISP_PRINT_H__

#include <stdio.h>

/**
 * DOC: overview
 *
 * MPP Display - Logging Macros
 *
 * Compile-time log level control via MPP_DISP_LOG_LEVEL.
 * Set in CMakeLists.txt or via -DMPP_DISP_LOG_LEVEL=<n> in CFLAGS.
 *
 * Levels: 0=ERROR, 1=WARN, 2=INFO, 3=DEBUG, 4=TRACE
 */

/* Log levels (higher = more verbose) */
#define DISP_LOG_ERROR   0
#define DISP_LOG_WARN    1
#define DISP_LOG_INFO    2
#define DISP_LOG_DEBUG   3
#define DISP_LOG_TRACE   4

/* Default: DEBUG level, override with -DMPP_DISP_LOG_LEVEL=<n> */
#ifndef MPP_DISP_LOG_LEVEL
#define MPP_DISP_LOG_LEVEL  DISP_LOG_WARN
#endif

/* ANSI terminal colors */
#define ANSI_RESET   "\033[0m"
#define ANSI_RED     "\033[1;31m"
#define ANSI_GREEN   "\033[1;32m"
#define ANSI_YELLOW  "\033[1;33m"
#define ANSI_BLUE    "\033[1;34m"
#define ANSI_CYAN    "\033[1;36m"

#define DISP_ERR(fmt, ...) \
	do { \
		if (DISP_LOG_ERROR <= MPP_DISP_LOG_LEVEL) \
			fprintf(stderr, "[MPP_DISP]%sERROR%s %s:%d: " fmt, \
				ANSI_RED, ANSI_RESET, __func__, __LINE__, \
				##__VA_ARGS__); \
	} while (0)

#define DISP_WARN(fmt, ...) \
	do { \
		if (DISP_LOG_WARN <= MPP_DISP_LOG_LEVEL) \
			fprintf(stderr, "[MPP_DISP]%sWARN%s %s:%d: " fmt, \
				ANSI_YELLOW, ANSI_RESET, __func__, __LINE__, \
				##__VA_ARGS__); \
	} while (0)

#define DISP_INFO(fmt, ...) \
	do { \
		if (DISP_LOG_INFO <= MPP_DISP_LOG_LEVEL) \
			fprintf(stderr, "[MPP_DISP]%sINFO%s %s:%d: " fmt, \
				ANSI_GREEN, ANSI_RESET, __func__, __LINE__, \
				##__VA_ARGS__); \
	} while (0)

#define DISP_DBG(fmt, ...) \
	do { \
		if (DISP_LOG_DEBUG <= MPP_DISP_LOG_LEVEL) \
			fprintf(stderr, "[MPP_DISP]%sDEBUG%s %s:%d: " fmt, \
				ANSI_BLUE, ANSI_RESET, __func__, __LINE__, \
				##__VA_ARGS__); \
	} while (0)

#define DISP_TRACE(fmt, ...) \
	do { \
		if (DISP_LOG_TRACE <= MPP_DISP_LOG_LEVEL) \
			fprintf(stderr, "[MPP_DISP]%sTRACE%s %s:%d: " fmt, \
				ANSI_CYAN, ANSI_RESET, __func__, __LINE__, \
				##__VA_ARGS__); \
	} while (0)

#endif /* __MPP_DISP_PRINT_H__ */
