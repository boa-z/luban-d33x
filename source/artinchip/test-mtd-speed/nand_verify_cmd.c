/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * NAND verify test command line entry
 *
 * nand_verify /dev/mtd13    one-shot cycle test: write -> read+verify -> erase + OOB
 * nand_verify -b 10 /dev    specify the test block
 * nand_verify -n 3 /dev     3 iterations per test (default 5)
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <getopt.h>
#include "nand_verify_core.h"

static void print_usage(const char *prog)
{
	printf("Usage: %s [options] <device>\n", prog);
	printf("Options:\n");
	printf("  -b <block>  test block number (skip auto detection)\n");
	printf("  -n <count>  iterations per test (default 5)\n");
	printf("  -h          show help\n");
	printf("\nExamples:\n");
	printf("  %s /dev/mtd8              cycle test (write+read+erase+OOB)\n", prog);
	printf("  %s -n 10 /dev/mtd8        10 iterations per test\n", prog);
	printf("  %s -b 5 /dev/mtd8         use block 5\n", prog);
}

int main(int argc, char *argv[])
{
	const char *dev = "/dev/mtd13";
	int opt;
	int block = -1, iterations = 5;

	while ((opt = getopt(argc, argv, "b:n:h")) != -1) {
		switch (opt) {
		case 'b':
			block = atoi(optarg);
			break;
		case 'n':
			iterations = atoi(optarg);
			break;
		case 'h':
		default:
			print_usage(argv[0]);
			return 0;
		}
	}

	if (optind < argc)
		dev = argv[optind];

	if (nand_verify_init(dev))
		return 1;

	if (iterations != 5)
		nand_verify_set_iterations(iterations);

	if (block >= 0) {
		if (nand_verify_set_block(block))
			return 1;
	}

	printf("\n========== NAND Verify ==========\n");
	printf("Device: %s\n", nand_verify_dev_name());
	printf("Page: %u B, Block: %u KB, Total: %u KB\n",
	       nand_verify_page_size(), nand_verify_block_size() / 1024,
	       nand_verify_capacity() / 1024);
	printf("Samples: %d\n", iterations);
	printf("==================================\n\n");

	/* Cycle tests: three granularities */
	printf("--- Cycle Tests ---\n");
	if (nand_verify_cycle()) {
		nand_verify_deinit();
		return 1;
	}
	printf("\n");

	/* OOB verify */
	printf("--- OOB Verify ---\n");
	nand_verify_oob();
	printf("\n");

	nand_verify_deinit();
	printf("Test complete\n");
	return 0;
}
