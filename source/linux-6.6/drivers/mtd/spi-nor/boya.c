// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/mtd/spi-nor.h>

#include "core.h"

static const struct flash_info boya_nor_parts[] = {
	{ "by25q128as", INFO(0x684018, 0, 64 * 1024, 256)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ | SPI_NOR_QUAD_READ) },
	{ "by25q256as", INFO(0x684019, 0, 64 * 1024, 512)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ | SPI_NOR_QUAD_READ)
		FIXUP_FLAGS(SPI_NOR_4B_OPCODES)},
};

const struct spi_nor_manufacturer spi_nor_boya = {
	.name = "boya",
	.parts = boya_nor_parts,
	.nparts = ARRAY_SIZE(boya_nor_parts),
};
