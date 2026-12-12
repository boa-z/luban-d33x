// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2022 ArtInChip
 *
 * Authors:
 *	keliang.liu <keliang.liu@artinchip.com>
 */

#ifndef __UBOOT__
#include <malloc.h>
#include <linux/device.h>
#include <linux/kernel.h>
#endif
#include <linux/bitops.h>
#include <linux/mtd/spinand.h>

#define SPINAND_MFR_FMSH			0xA1

#define FM25S01B_STATUS_ECC_MASK		GENMASK(6, 4)
#define FM25S01B_STATUS_ECC_NO_BITFLIPS		(0)
#define FM25S01B_STATUS_ECC_HAS_1_3_BITFLIPS	BIT(4)
#define FM25S01B_STATUS_ECC_HAS_4_6_BITFLIPS	GENMASK(5, 4)
#define FM25S01B_STATUS_ECC_HAS_7_8_BITFLIPS	(BIT(6) | BIT(4))
#define FM25S01B_STATUS_ECC_UNCOR_ERROR		BIT(5)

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

static int fm25s01a_ooblayout_ecc(struct mtd_info *mtd, int section,
				  struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	region->offset = mtd->oobsize;
	region->length = 0;

	return 0;
}

static int fm25s01a_ooblayout_free(struct mtd_info *mtd, int section,
				   struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	/* Reserve 2 bytes for the BBM. */
	region->offset = 2;
	region->length = mtd->oobsize - 2;

	return 0;
}

static const struct mtd_ooblayout_ops fm25s01a_ooblayout = {
	.ecc = fm25s01a_ooblayout_ecc,
	.rfree = fm25s01a_ooblayout_free,
};

static int fm25s01b_ooblayout_ecc(struct mtd_info *mtd, int section,
				  struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;

	/* Internal ECC parity data: 0x840 - 0x87f */
	region->offset = 64;
	region->length = 64;

	return 0;
}

static int fm25s01b_ooblayout_free(struct mtd_info *mtd, int section,
				   struct mtd_oob_region *region)
{
	if (section > 3)
		return -ERANGE;

	/* User meta data I, protected by ECC. */
	region->offset = (16 * section) + 4;
	region->length = 12;

	return 0;
}

static const struct mtd_ooblayout_ops fm25s01b_ooblayout = {
	.ecc = fm25s01b_ooblayout_ecc,
	.rfree = fm25s01b_ooblayout_free,
};

static int fm25s01_select_target(struct spinand_device *spinand,
				  unsigned int target)
{
	struct spi_mem_op op = SPI_MEM_OP(SPI_MEM_OP_CMD(0xc2, 1),
					  SPI_MEM_OP_NO_ADDR,
					  SPI_MEM_OP_NO_DUMMY,
					  SPI_MEM_OP_DATA_OUT(1,
							spinand->scratchbuf,
							1));

	*spinand->scratchbuf = target;
	return spi_mem_exec_op(spinand->slave, &op);
}

static int fm25s01_ecc_get_status(struct spinand_device *spinand,
				      u8 status)
{
	switch (status & STATUS_ECC_MASK) {
	case STATUS_ECC_NO_BITFLIPS:
		return 0;

	case STATUS_ECC_UNCOR_ERROR:
		return -EBADMSG;

	case STATUS_ECC_HAS_BITFLIPS:
		return ((status & STATUS_ECC_MASK) >> 4);

	default:
		break;
	}

	return -EINVAL;
}

static int fm25s01b_ecc_get_status(struct spinand_device *spinand,
				   u8 status)
{
	switch (status & FM25S01B_STATUS_ECC_MASK) {
	case FM25S01B_STATUS_ECC_NO_BITFLIPS:
		return 0;
	case FM25S01B_STATUS_ECC_HAS_1_3_BITFLIPS:
		return 3;
	case FM25S01B_STATUS_ECC_HAS_4_6_BITFLIPS:
		return 6;
	case FM25S01B_STATUS_ECC_HAS_7_8_BITFLIPS:
		return 8;
	case FM25S01B_STATUS_ECC_UNCOR_ERROR:
		return -EBADMSG;
	default:
		break;
	}

	return -EINVAL;
}

static const struct spinand_info fmsh_spinand_table[] = {
	SPINAND_INFO("FM25S01",
		     SPINAND_ID(0xA1),
		     NAND_MEMORG(1, 2048, 64, 64, 1024, 1, 1, 1),
		     NAND_ECCREQ(1, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&fm25s01a_ooblayout, fm25s01_ecc_get_status),
			 SPINAND_SELECT_TARGET(fm25s01_select_target)),
	SPINAND_INFO("FM25S01A",
		     SPINAND_ID(0xE4),
		     NAND_MEMORG(1, 2048, 64, 64, 1024, 1, 1, 1),
		     NAND_ECCREQ(1, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&fm25s01a_ooblayout, fm25s01_ecc_get_status),
			 SPINAND_SELECT_TARGET(fm25s01_select_target)),
	SPINAND_INFO("FM25S01B",
		     SPINAND_ID(0xD4),
		     NAND_MEMORG(1, 2048, 128, 64, 1024, 1, 1, 1),
		     NAND_ECCREQ(8, 512),
		     SPINAND_INFO_OP_VARIANTS(&read_cache_variants,
					      &write_cache_variants,
					      &update_cache_variants),
		     SPINAND_HAS_QE_BIT,
		     SPINAND_ECCINFO(&fm25s01b_ooblayout,
				     fm25s01b_ecc_get_status)),
};

static int fmsh_spinand_init(struct spinand_device *spinand)
{
	pr_info("FudanMicro %s \n", __func__);

	return 0;
}

static void fmsh_spinand_cleanup(struct spinand_device *spinand)
{
	pr_info("FudanMicro %s \n", __func__);
}

static int fmsh_spinand_detect(struct spinand_device *spinand)
{
	u8 *id = spinand->id.data;
	int ret;

	if (id[1] != SPINAND_MFR_FMSH)
		return 0;

	ret = spinand_match_and_init(spinand, fmsh_spinand_table,
				     ARRAY_SIZE(fmsh_spinand_table),
				     &id[2]);
	if (ret)
		return ret;

	return 1;
}

static const struct spinand_manufacturer_ops fmsh_spinand_manuf_ops = {
	.detect = fmsh_spinand_detect,
	.init = fmsh_spinand_init,
	.cleanup = fmsh_spinand_cleanup
};

const struct spinand_manufacturer fmsh_spinand_manufacturer = {
	.id = SPINAND_MFR_FMSH,
	.name = "FudanMicro",
	.ops = &fmsh_spinand_manuf_ops,
};
