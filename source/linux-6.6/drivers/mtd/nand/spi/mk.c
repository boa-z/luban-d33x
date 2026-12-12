// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 */

#include <linux/device.h>
#include <linux/kernel.h>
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
	.free = mksv12g_ooblayout_free,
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
	.free = mksv4g_ooblayout_free,
};

static int mksv1gilae_ecc_get_status(struct spinand_device *spinand, u8 status)
{
	struct spi_mem_op op = SPINAND_GET_FEATURE_OP(0xd0, spinand->scratchbuf);
	u8 eccse;
	int ret;

	switch (status & MK_STATUS_ECC_MASK) {
	case MK_STATUS_ECC_NO:
		return 0;

	case MK_STATUS_ECC_UNCOR:
		return -EBADMSG;

	case MK_STATUS_ECC_MAX:
		return 8;

	case MK_STATUS_ECC_LOW:
		ret = spi_mem_exec_op(spinand->spimem, &op);
		if (ret)
			return ret;

		eccse = *spinand->scratchbuf & MK_FEATURE_ECCSE_MASK;
		return 4 + eccse;

	default:
		break;
	}

	return -EINVAL;
}

static const struct spinand_info mk_spinand_table[] = {
	SPINAND_INFO("MKSV1GIL-AE",
		     SPINAND_ID(SPINAND_READID_METHOD_OPCODE_DUMMY, 0x0A),
		     NAND_MEMORG(1, 2048, 128, 64, 1024, 20, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv12g_ooblayout,
				     mksv1gilae_ecc_get_status)),
	SPINAND_INFO("MKSV2GIL-AE",
		     SPINAND_ID(SPINAND_READID_METHOD_OPCODE_DUMMY, 0x0B),
		     NAND_MEMORG(1, 2048, 128, 64, 2048, 40, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv12g_ooblayout,
				     mksv1gilae_ecc_get_status)),
	SPINAND_INFO("MKSV4GIL-AE",
		     SPINAND_ID(SPINAND_READID_METHOD_OPCODE_DUMMY, 0x0C),
		     NAND_MEMORG(1, 4096, 256, 64, 2048, 40, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&mksv4g_ooblayout,
				     mksv1gilae_ecc_get_status)),
};

static const struct spinand_manufacturer_ops mk_spinand_manuf_ops = {
};

const struct spinand_manufacturer mk_spinand_manufacturer = {
	.id = SPINAND_MFR_MK,
	.name = "MK",
	.chips = mk_spinand_table,
	.nchips = ARRAY_SIZE(mk_spinand_table),
	.ops = &mk_spinand_manuf_ops,
};
