// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2022-2026 ArtInChip
 *
 * Authors:
 *	geo.dong <guojun.dong@artinchip.com>
 */

#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/mtd/spinand.h>

#define SPINAND_MFR_DOSILICON			0xE5

static SPINAND_OP_VARIANTS(read_cache_variants,
		SPINAND_PAGE_READ_FROM_CACHE_QUADIO_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_X4_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_DUALIO_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_X2_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_OP(true, 0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_OP(false, 0, 1, NULL, 0));

static SPINAND_OP_VARIANTS(write_cache_variants,
		SPINAND_PROG_LOAD_X4(true, 0, NULL, 0),
		SPINAND_PROG_LOAD(true, 0, NULL, 0));

static SPINAND_OP_VARIANTS(update_cache_variants,
		SPINAND_PROG_LOAD_X4(false, 0, NULL, 0),
		SPINAND_PROG_LOAD(false, 0, NULL, 0));

/*
 * OOB layout (64B), 16 bytes per sector:
 *   M2 (2B) | M1 (2B) | R1 (4B, user) | ECC parity (8B)
 */
static int ds35x_ooblayout_ecc(struct mtd_info *mtd, int section,
			       struct mtd_oob_region *region)
{
	if (section > 3)
		return -ERANGE;

	region->offset = (16 * section) + 8;
	region->length = 8;

	return 0;
}

static int ds35x_ooblayout_free(struct mtd_info *mtd, int section,
				struct mtd_oob_region *region)
{
	if (section > 3)
		return -ERANGE;

	region->offset = (16 * section) + 4;
	region->length = 4;

	return 0;
}

static const struct mtd_ooblayout_ops ds35x_ooblayout = {
	.ecc = ds35x_ooblayout_ecc,
	.free = ds35x_ooblayout_free,
};

static int ds35x_ecc_get_status(struct spinand_device *spinand, u8 status)
{
	switch (status & STATUS_ECC_MASK) {
	case STATUS_ECC_NO_BITFLIPS:
		return 0;

	/* 1 - 4 bits corrected */
	case STATUS_ECC_HAS_BITFLIPS:
		return 4;

	/* more than 4 bits, not corrected */
	case STATUS_ECC_UNCOR_ERROR:
		return -EBADMSG;

	default:
		break;
	}

	return -EINVAL;
}

static const struct spinand_info dosilicon_spinand_table[] = {
	SPINAND_INFO("DS35Q1GA-IB",
		     SPINAND_ID(SPINAND_READID_METHOD_OPCODE_ADDR, 0x71),
		     NAND_MEMORG(1, 2048, 64, 64, 1024, 20, 1, 1, 1),
		     NAND_ECCREQ(4, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&ds35x_ooblayout,
				     ds35x_ecc_get_status)),
	SPINAND_INFO("DS35Q2GA-IB",
		     SPINAND_ID(SPINAND_READID_METHOD_OPCODE_ADDR, 0x72),
		     NAND_MEMORG(1, 2048, 64, 64, 2048, 40, 2, 1, 1),
		     NAND_ECCREQ(4, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&ds35x_ooblayout,
				     ds35x_ecc_get_status)),
};

static int dosilicon_spinand_init(struct spinand_device *spinand)
{
	return 0;
}

static void dosilicon_spinand_cleanup(struct spinand_device *spinand)
{
}

static const struct spinand_manufacturer_ops dosilicon_spinand_manuf_ops = {
	.init = dosilicon_spinand_init,
	.cleanup = dosilicon_spinand_cleanup,
};

const struct spinand_manufacturer dosilicon_spinand_manufacturer = {
	.id = SPINAND_MFR_DOSILICON,
	.name = "Dosilicon",
	.chips = dosilicon_spinand_table,
	.nchips = ARRAY_SIZE(dosilicon_spinand_table),
	.ops = &dosilicon_spinand_manuf_ops,
};
