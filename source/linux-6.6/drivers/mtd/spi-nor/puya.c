// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026 ArtInChip
 */

#include <linux/mtd/spi-nor.h>

#include "core.h"

static const struct flash_info puya_nor_parts[] = {
	/* Puya Semiconductor */
	{ "PY25Q128HA", INFO(0x852018, 0, 64 * 1024, 256)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ |
			      SPI_NOR_QUAD_READ) },
	{ "PY25Q256HB", INFO(0x852019, 0, 64 * 1024, 512)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ |
			      SPI_NOR_QUAD_READ)
		FIXUP_FLAGS(SPI_NOR_4B_OPCODES) },
	{ "PY25Q512HB", INFO(0x85201a, 0, 64 * 1024, 1024)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ |
			      SPI_NOR_QUAD_READ)
		FIXUP_FLAGS(SPI_NOR_4B_OPCODES) },
};

const struct spi_nor_manufacturer spi_nor_puya = {
	.name = "puya",
	.parts = puya_nor_parts,
	.nparts = ARRAY_SIZE(puya_nor_parts),
};
