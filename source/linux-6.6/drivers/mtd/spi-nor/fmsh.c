// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/mtd/spi-nor.h>

#include "core.h"

static const struct flash_info fmsh_nor_parts[] = {
	{ "fm25q128", INFO(0xa14018, 0, 64 * 1024, 256)
		NO_SFDP_FLAGS(SECT_4K | SPI_NOR_DUAL_READ | SPI_NOR_QUAD_READ) },
};

const struct spi_nor_manufacturer spi_nor_fmsh = {
	.name = "fmsh",
	.parts = fmsh_nor_parts,
	.nparts = ARRAY_SIZE(fmsh_nor_parts),
};
