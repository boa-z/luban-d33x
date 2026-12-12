// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026 ArtInChip
 */

#ifndef __UBOOT__
#include <malloc.h>
#include <linux/device.h>
#include <linux/kernel.h>
#endif
#include <linux/bitops.h>
#include <linux/mtd/spinand.h>

#define SPINAND_MFR_MK				0xF2

/*
 * ECC status: 4 bits across two registers
 *   Status  C0H: bit5=ECCS1, bit4=ECCS0
 *   Feature D0H: bit1=ECCSE1, bit0=ECCSE0
 *
 *   ECCS1:0  ECCSE1:0   bitflips
 *   00       xx          0
 *   01       0..3        4..7
 *   10       xx          uncorrectable
 *   11       xx          8 (max, corrected)
 */
#define MK_STATUS_ECC_MASK		(BIT(5) | BIT(4))
#define MK_STATUS_ECC_NO		(0)
#define MK_STATUS_ECC_LOW		BIT(4)
#define MK_STATUS_ECC_UNCOR		BIT(5)
#define MK_STATUS_ECC_MAX		(BIT(5) | BIT(4))
#define MK_FEATURE_ECCSE_MASK		(BIT(1) | BIT(0))

static SPINAND_OP_VARIANTS(read_cache_variants,
		SPINAND_PAGE_READ_FROM_CACHE_X4_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_X2_OP(0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_OP(true, 0, 1, NULL, 0),
		SPINAND_PAGE_READ_FROM_CACHE_OP(false, 0, 1, NULL, 0));

static SPINAND_OP_VARIANTS(write_cache_variants,
		SPINAND_PROG_LOAD_X4(true, 0, NULL, 0),
		SPINAND_PROG_LOAD(true, 0, NULL, 0));

static SPINAND_OP_VARIANTS(update_cache_variants,
		SPINAND_PROG_LOAD_X4(false, 0, NULL, 0),
		SPINAND_PROG_LOAD(false, 0, NULL, 0));

static int mksv12g_ooblayout_ecc(struct mtd_info *mtd, int section,
				 struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	region->offset = 64;
	region->length = 64;

	return 0;
}

static int mksv12g_ooblayout_free(struct mtd_info *mtd, int section,
				  struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	/* Reserve 2 bytes for the BBM. */
	region->offset = 2;
	region->length = 62;

	return 0;
}

static const struct mtd_ooblayout_ops mksv12g_ooblayout = {
	.ecc = mksv12g_ooblayout_ecc,
	.rfree = mksv12g_ooblayout_free,
};

static int mksv4g_ooblayout_ecc(struct mtd_info *mtd, int section,
				struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	region->offset = 128;
	region->length = 128;

	return 0;
}

static int mksv4g_ooblayout_free(struct mtd_info *mtd, int section,
				 struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	/* Reserve 2 bytes for the BBM. */
	region->offset = 2;
	region->length = 126;

	return 0;
}

static const struct mtd_ooblayout_ops mksv4g_ooblayout = {
	.ecc = mksv4g_ooblayout_ecc,
	.rfree = mksv4g_ooblayout_free,
};

static int mksv1gilae_ecc_get_status(struct spinand_device *spinand, u8 status)
{
	u8 eccse;
	struct spi_mem_op op = SPINAND_GET_FEATURE_OP(0xd0, &eccse);
	int ret;

	switch (status & MK_STATUS_ECC_MASK) {
	case MK_STATUS_ECC_NO:
		return 0;

	case MK_STATUS_ECC_UNCOR:
		return -EBADMSG;

	case MK_STATUS_ECC_MAX:
		return 8;

	case MK_STATUS_ECC_LOW:
		ret = spi_mem_exec_op(spinand->slave, &op);
		if (ret)
			return ret;

		return 4 + (eccse & MK_FEATURE_ECCSE_MASK);

	default:
		break;
	}

	return -EINVAL;
}

static const struct spinand_info mk_spinand_table[] = {
	SPINAND_INFO("MKSV1GIL-AE",
		     SPINAND_ID(0x0A),
		     NAND_MEMORG(1, 2048, 128, 64, 1024, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv12g_ooblayout,
				     mksv1gilae_ecc_get_status)),
	SPINAND_INFO("MKSV2GIL-AE",
		     SPINAND_ID(0x0B),
		     NAND_MEMORG(1, 2048, 128, 64, 2048, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv12g_ooblayout,
				     mksv1gilae_ecc_get_status)),
	SPINAND_INFO("MKSV4GIL-AE",
		     SPINAND_ID(0x0C),
		     NAND_MEMORG(1, 4096, 256, 64, 2048, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv4g_ooblayout,
				     mksv1gilae_ecc_get_status)),
};

static int mk_spinand_init(struct spinand_device *spinand)
{
	return 0;
}

static int mk_spinand_detect(struct spinand_device *spinand)
{
	u8 *id = spinand->id.data;
	int ret;

	if (id[1] != SPINAND_MFR_MK)
		return 0;

	ret = spinand_match_and_init(spinand, mk_spinand_table,
				     ARRAY_SIZE(mk_spinand_table), &id[2]);
	if (ret)
		return ret;

	return 1;
}

static const struct spinand_manufacturer_ops mk_spinand_manuf_ops = {
	.detect = mk_spinand_detect,
	.init = mk_spinand_init,
};

const struct spinand_manufacturer mk_spinand_manufacturer = {
	.id = SPINAND_MFR_MK,
	.name = "MK",
	.ops = &mk_spinand_manuf_ops,
};
