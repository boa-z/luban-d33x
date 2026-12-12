// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2021-2026 ArtInChip Technology Co., Ltd
 * Author: Dehuang Wu <dehuang.wu@artinchip.com>
 */
#include <common.h>
#include <command.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <malloc.h>
#include <artinchip/aicupg.h>
#include <mtd.h>
#include <env.h>
#include <linux/mtd/nand.h>
#include <linux/mtd/mtd.h>
#include "./nand_fwc_priv.h"
#include "./nand_fwc_spl.h"
#include "./spi_enc_spl.h"
#include <u-boot/crc.h>

#undef SPL_NAND_IMAGE_BACKUP_NUM
#undef PAGE_TABLE_MAX_ENTRY
#define SPL_NAND_GOOD_BLOCKS_NUM 4
#define SPL_NAND_IMAGE_BACKUP_NUM 2
#define PAGE_CNT_PER_BLOCK        64
#define PAGE_TABLE_MAX_ENTRY     127
/* #define PAGE_TABLE_MAX_ENTRY      ((PAGE_CNT_PER_BLOCK * 2) - 1) */
#define SLICE_DEFAULT_SIZE        2048
#define PAGE_TABLE_USE_SIZE       2048
#define PAGE_MAX_SIZE             4096
#define SPL_CANDIDATE_BLOCK_NUM   18
#define SPL_INVALID_BLOCK_IDX     0xFFFFFFFF
#define SPL_INVALID_PAGE_ADDR     0xFFFFFFFF

#define ROUNDUP(x, y)	(((x) + ((y) - 1)) & ~((y) - 1))

struct pt_nand_page_table_head {
	char magic[4]; /* AICP: AIC Page table */
	u16 entry_cnt;
	u16 page_size;
	u8  pages_per_block;
	u8  blocks; /* Block number in SPI NAND */
	u8  planes; /* Plane number in SPI NAND: Max 2 in market avaialbe devices */
	u8  pad; /* Padding it to fit size 20 bytes */
};

/*
 * FSBL page data store in 4 block's NAND Page. This structure is used to keep
 * all 4 NAND page address that storing FSBL page data, and keep that page data
 * checksum value(Actually is ~checksum (inverted)).
 */
struct pt_nand_page_table_entry {
	u32 pageaddr[SPL_NAND_IMAGE_BACKUP_NUM]; /* Page address in block */
	u32 checksum; /* Page data checksum/crc32 value */
};

/*
 * Page Table
 *
 * Page table store page and data checksum information of FSBL.
 *
 * FSBL data will be splited into a lot of 2KB slices, each slice use one NAND
 * page to store it. Programmer and BROM don't care the actual NAND page size
 * is 2KB or 4KB or greater, just use the first 2KB(Not support page size less
 * than 2KB NAND).
 *
 * Every slice has 4 backup, that means 4 pages in 4 different good blocks.
 * Page table is used to keep these page address information and checksum for
 * every slice.
 *
 * Page table always store in the first page of blocks.
 */
struct pt_nand_page_table {
	struct pt_nand_page_table_head head;
	struct pt_nand_page_table_entry entry[PAGE_TABLE_MAX_ENTRY];
};

struct aicupg_nand_spl {
	struct mtd_info *mtd;
	u32 spl_blocks[SPL_NAND_GOOD_BLOCKS_NUM];
	u32 rx_size;
	u32 buf_size;
	u8 *image_buf;
	u32 spienc_tweak;
};

static struct aicupg_nand_spl g_nand_spl;

/*
 * FSBL(SPL) candidate block search table
 *
 * This table define 16 candidate block numbers to save FSBL(First Stage Boot
 * Loader).
 *
 * How to use it:
 * - FSBL Programmer
 *   When program FSBL, programmer need to find out first 4 good blocks in this
 *   order, then program FSBL to those blocks, including Page table.
 * - BROM
 *   BROM shall try to read the FSBL in order of block id in this table, and
 *   BROM only try to read FSBL in first good block.
 *
 * Why to do this:
 * - Reason
 *   AIC solution need to support some bad NANDs, those NANDs can't guarantee
 *   first 4 blocks are good, so AIC designed this candidate search table to
 *   increase the find-out good block rate.
 *   This table is fixed, blocks distributes in first 1024 blocks.
 */
static u32 spl_candidate_block_table[SPL_CANDIDATE_BLOCK_NUM] = {
	0,   1,	  2,   3,   202, 32,  312, 296, 142,
	136, 392, 526, 452, 708, 810, 552, 906, 674,
};
/*
 * 0xFF is good block mark value.
 * 0xAC is AIC SPL reserved mark value.
 */
#define SPL_BLOCK_MARK 0xAC
#define IS_BADBLOCK(oob0, oob1)                                                \
	(((oob0) != 0xFF && (oob0) != SPL_BLOCK_MARK) || ((oob1) != 0xFF))

#define IS_SPLBLOCK(oob0, oob1) (((oob0) == SPL_BLOCK_MARK))

#ifdef DEBUG
static void mtd_dump_buf(const u8 *buf, uint len)
{
	int i, j;

	for (i = 0; i < len; ) {
		printf("0x%08x:\t", i);
		for (j = 0; j < 8; j++)
			printf("%02x ", buf[i + j]);
		printf(" ");
		i += 8;
		for (j = 0; j < 8; j++)
			printf("%02x ", buf[i + j]);
		printf("\n");
		i += 8;
	}
}
#endif

static s32 get_good_blocks_for_spl(struct mtd_info *mtd, u32 *spl_blocks,
				   u32 *blkmark, u32 num)
{
	struct mtd_oob_ops ops;
	ulong bad_block_mark_flag_for_test = 0;
	char *env_bad_bock_mark_flag;
	loff_t offs;
	s32 ret, i, blkidx, cnt;
	u8 buf[4] = {0};

	ret = 0;
	cnt = 0;

	/*
	 * bad_block_mark_flag in ENV is for test
	 *
	 * if bad_block_mark_flag = 0xFF, means first 8 candidate blocks is
	 * marked as bad block.
	 */
	env_bad_bock_mark_flag = env_get("bad_block_mark_flag");
	if (env_bad_bock_mark_flag)
		bad_block_mark_flag_for_test =
			hextoul(env_bad_bock_mark_flag, NULL);

	memset(&ops, 0, sizeof(struct mtd_oob_ops));
	ops.ooblen = 2;
	ops.oobbuf = buf;
	ops.mode = MTD_OPS_RAW;

	for (i = 0; i < num; i++)
		spl_blocks[i] = SPL_INVALID_BLOCK_IDX;

	for (i = 0; i < SPL_CANDIDATE_BLOCK_NUM; i++) {
		blkidx = spl_candidate_block_table[i];

		/* For multi-plane device, don't use block 1 & 3, because
		 * boot rom cannot read data from block 1 and 3
		 */
		/* if ((nand->memorg.planes_per_lun != 1) && */
		/*     (blkidx == 1 || blkidx == 3)) */
		/* 	continue; */
		offs = mtd->erasesize * blkidx;
		ret = mtd_read_oob(mtd, offs, &ops);
		if (ret) {
			pr_err("Read OOB from block %d failed. ret = %d\n", blkidx, ret);
			continue;
		}
		if (IS_BADBLOCK(buf[0], buf[1])) {
			pr_err("Block %d is bad 0x%x 0x%x.\n", blkidx, buf[0],
			       buf[1]);
			continue;
		}
		if (bad_block_mark_flag_for_test & (1 << i)) {
			pr_err("Block %d is marked as bad for test.\n", blkidx);
			continue;
		}
		if (IS_SPLBLOCK(buf[0], buf[1]))
			/* Block already marked as SPL block */
			blkmark[cnt] = 1;
		else
			blkmark[cnt] = 0;

		/* Found one good block */
		pr_info("Found good block %d\n", blkidx);
		spl_blocks[cnt++] = blkidx;
		if (cnt == num)
			break;
	}

	if (cnt == 0)
		ret = -1;

	return ret;
}

static s32 mark_image_block_as_reserved(struct mtd_info *mtd, u32 blkidx)
{
	struct nand_device *nand = mtd_to_nanddev(mtd);
	struct mtd_oob_ops ops;
	struct nand_pos pos;
	loff_t offs;
	s32 ret;
	u32 entry;
	u8 buf[4];

	memset(&ops, 0, sizeof(struct mtd_oob_ops));
	/* Mark SPL reserve at OOB */
	buf[0] = SPL_BLOCK_MARK;
	ops.ooblen = 1;
	ops.oobbuf = buf;

	ret = 0;
	offs = mtd->erasesize * blkidx;

	ret = mtd_write_oob(mtd, offs, &ops);
	if (ret) {
		pr_err("Mark blk %d as bad failed.\n", blkidx);
		return ret;
	}
	nanddev_offs_to_pos(nand, offs, &pos);
	entry = nanddev_bbt_pos_to_entry(nand, &pos);
	ret = nanddev_bbt_set_block_status(nand, entry,
					   NAND_BBT_BLOCK_FACTORY_BAD);

	if (ret)
		pr_err("Set blk %d bad status failed.\n", blkidx);
	pr_info("Set blk %d bad status OK.\n", blkidx);
	return ret;
}

/*
 * Mark SPL reserve blocks, so that UBI and other partition  won't use it
 */
s32 nand_fwc_spl_reserve_blocks(void)
{
	u32 spl_blocks[SPL_NAND_IMAGE_BACKUP_NUM];
	u32 block_mark[SPL_NAND_IMAGE_BACKUP_NUM];
	struct mtd_info *mtd;
	s32 ret, i;

	mtd = get_mtd_device(NULL, 0);
	if (IS_ERR_OR_NULL(mtd)) {
		pr_err("There is no mtd device.\n");
		return -1;
	}
	ret = get_good_blocks_for_spl(mtd, spl_blocks, block_mark,
				      SPL_NAND_IMAGE_BACKUP_NUM);

	if (ret) {
		pr_err("Get SPL blocks failed.\n");
		return ret;
	}

	for (i = 0; i < SPL_NAND_IMAGE_BACKUP_NUM; i++) {
		if (spl_blocks[i] != SPL_INVALID_BLOCK_IDX) {
			if (spl_blocks[i] < 4) /* Don't mark first 4 blocks */
				continue;
			if (block_mark[i])
				continue;
			/* Not marked yet, mark it */
			ret = mark_image_block_as_reserved(mtd, spl_blocks[i]);
			if (ret) {
				pr_err("Mark SPL block failed.\n");
				return -1;
			}
		}
	}

	return 0;
}

static s32 nand_spl_get_good_blocks(struct aicupg_nand_spl *spl)
{
	u32 block_mark[SPL_NAND_GOOD_BLOCKS_NUM];
	s32 ret;

	ret = get_good_blocks_for_spl(spl->mtd, spl->spl_blocks, block_mark,
				      SPL_NAND_GOOD_BLOCKS_NUM);
	if (ret) {
		pr_err("Get blocks for SPL failed.\n");
		return -1;
	}

	return ret;
}

static s32 nand_spl_erase_image_blocks(struct aicupg_nand_spl *spl)
{
	struct erase_info erase_op = {};
	loff_t offs;
	u32 blkidx;
	s32 ret = 0, i;

	for (i = 0; i < SPL_NAND_GOOD_BLOCKS_NUM; i++) {
		blkidx = spl->spl_blocks[i];
		if (blkidx == SPL_INVALID_BLOCK_IDX)
			continue;
		offs = spl->mtd->erasesize * blkidx;
		erase_op.mtd = spl->mtd;
		erase_op.addr = offs;
		erase_op.len = spl->mtd->erasesize;
		erase_op.scrub = true;
		ret = mtd_erase(spl->mtd, &erase_op);
		if (ret) {
			pr_err("Erase block %d failed.\n", blkidx);
			return ret;
		}
	}
	return ret;
}

static u32 calc_page_checksum(u8 *buf, u32 size)
{
	u32 i, val, sum, rest, cnt;
	u8 *p;
	u32 *p32;

	p = buf;
	i = 0;
	sum = 0;
	cnt = size >> 2;

	if ((unsigned long)buf & 0x3) {
		for (i = 0; i < cnt; i++) {
			p = &buf[i * 4];
			val = (p[3] << 24) | (p[2] << 16) | (p[1] << 8) | p[0];
			sum += val;
		}
	} else {
		p32 = (u32 *)buf;
		for (i = 0; i < cnt; i++) {
			sum += *p32;
			p32++;
		}
	}

	/* Calculate not 32 bit aligned part */
	rest = size - (cnt << 2);
	p = &buf[cnt * 4];
	val = 0;
	for (i = 0; i < rest; i++)
		val += (p[i] << (i * 8));
	sum += val;

	return sum;
}

static u8 page_write_buf[4096 + 4];
static s32 nand_fwc_spl_program(struct fwc_info *fwc, struct aicupg_nand_spl *spl)
{
	int ret = 0;
	u8 *image_start, *p;
	u32 image_size;
	u8 *image_end;
	u32 goodblocks[2 * SPL_NAND_IMAGE_BACKUP_NUM];
	u32 page_size, pcnt = 0, pgidx, i, pa, blkidx, sumval;
	u8 *page_data, *write_buf;
	struct pt_nand_page_table pt;
	loff_t offs;
	size_t retlen;

	/* Keep unused fields and invalid pageaddr as 0xFF */
	memset(&pt, 0xFF, sizeof(pt));

	/* CRC covers the image size from metadata, not the padded buffer */
	fwc->calc_partition_crc = 0;
	fwc->calc_partition_crc = crc32(fwc->calc_partition_crc,
					spl->image_buf, fwc->meta.size);

	image_start = spl->image_buf;
	image_size = spl->buf_size;
	image_end = image_start + image_size;

	write_buf = page_write_buf;
	page_size = spl->mtd->writesize;
	page_data = write_buf + 3;
	memcpy(goodblocks, spl->spl_blocks, sizeof(spl->spl_blocks));

	pt.head.magic[0] = 'A';
	pt.head.magic[1] = 'I';
	pt.head.magic[2] = 'C';
	pt.head.magic[3] = 'P';
	pt.head.page_size = page_size;
	pt.head.pages_per_block = spl->mtd->erasesize / spl->mtd->writesize;
	pt.head.blocks = spl->mtd->size / spl->mtd->erasesize;
	pt.head.planes = mtd_to_nanddev(spl->mtd)->memorg.planes_per_lun;;
	memcpy(goodblocks, spl->spl_blocks, sizeof(spl->spl_blocks));

	pcnt = image_size / page_size;
	if (image_size & (page_size - 1))
		pcnt++;
	pt.head.entry_cnt = pcnt + 1;

	/* Build pagetable */
	p = image_start;
	for (pgidx = 1; pgidx < pcnt + 1; pgidx++) {
		if ((p + page_size) <= image_end)
			image_size = page_size;
		else
			image_size = image_end - p;

		memset(page_data, 0xFF, page_size);
		memcpy(page_data, p, image_size);
		p += image_size;

		sumval = calc_page_checksum(page_data, page_size);
		pt.entry[pgidx].checksum = sumval;

		for (i = 0; i < SPL_NAND_IMAGE_BACKUP_NUM; i++) {
			blkidx = goodblocks[2 * i];
			if (blkidx == SPL_INVALID_BLOCK_IDX) {
				pr_debug("%s, block id is invalid\n", __func__);
				continue;
			}
			pa = (blkidx << 6) + pgidx;
			pt.entry[pgidx].pageaddr[i] = pa;
		}
	}

	pgidx = 0;
	for (i = 0; i < SPL_NAND_IMAGE_BACKUP_NUM; i++) {
		blkidx = goodblocks[2 * i];
		if (blkidx == SPL_INVALID_BLOCK_IDX) {
			pr_debug("%s, block id is invalid\n", __func__);
			continue;
		}
		pa = (blkidx << 6) + pgidx;
		pt.entry[0].pageaddr[i] = pa;
	}
	pt.entry[0].checksum = 0;
	memset(page_data, 0xFF, PAGE_TABLE_USE_SIZE);
	memcpy(page_data, &pt, sizeof(pt));
	sumval = calc_page_checksum(page_data, PAGE_TABLE_USE_SIZE);
	pt.entry[0].checksum = ~sumval;


	for (i = 0; i < SPL_NAND_IMAGE_BACKUP_NUM; i++) {
		/*
		 * Page table
		 */
		pa = pt.entry[0].pageaddr[i];
		if (pa == SPL_INVALID_PAGE_ADDR) {
			pr_debug("%s, no good block for SPL backup %d\n", __func__, i);
			continue;
		}

		memset(page_data, 0xFF, page_size);
		memcpy(page_data, &pt, sizeof(pt));

		offs = pa * spl->mtd->writesize;
		/* pr_debug("Write data to blk %d pa 0x%x, off 0x%x\n", */
		/* 			spl->spl_blocks[i * 2], pa, (u32)offs); */
#ifdef CONFIG_ARTINCHIP_SPIENC
		spi_enc_set_bypass(AIC_SPIENC_BYPASS_ENABLE);
#endif
		mtd_write(spl->mtd, offs, page_size, &retlen, write_buf + 3);
#ifdef CONFIG_ARTINCHIP_SPIENC
		spi_enc_set_bypass(AIC_SPIENC_BYPASS_DISABLE);
#endif

		p = image_start;
		for (pgidx = 1; pgidx < pcnt + 1; pgidx++) {
			if ((p + page_size) <= image_end)
				image_size = page_size;
			else
				image_size = image_end - p;
			memset(page_data, 0xFF, page_size);
			memcpy(page_data, p, image_size);

			p += image_size;
			pa = pt.entry[pgidx].pageaddr[i];
			offs = pa * spl->mtd->writesize;
			/* pr_debug("Write data to blk %d pa 0x%x, off 0x%x\n", */
			/* 		spl->spl_blocks[i * 2], pa, (u32)offs); */
			ret = mtd_write(spl->mtd, offs, page_size, &retlen,
					write_buf + 3);
		}
	}

	return 0;
}

static s32 verify_page_table(struct aicupg_nand_spl *spl, u32 blkidx,
			     struct pt_nand_page_table *pt, u32 len)
{
	u8 page_data[PAGE_MAX_SIZE] = {0};
	struct mtd_oob_ops ops;
	struct mtd_info *mtd;
	loff_t offs;
	u32 sumval;
	s32 ret;

	mtd = spl->mtd;
	offs = mtd->erasesize * blkidx;

	memset(&ops, 0, sizeof(struct mtd_oob_ops));
	ops.len = PAGE_TABLE_USE_SIZE;
	ops.datbuf = page_data;
	//ops.mode = MTD_OPS_AUTO_OOB;

#ifdef CONFIG_ARTINCHIP_SPIENC
	spi_enc_set_bypass(AIC_SPIENC_BYPASS_ENABLE);
#endif
	ret = mtd_read_oob(mtd, offs, &ops);
#ifdef CONFIG_ARTINCHIP_SPIENC
	spi_enc_set_bypass(AIC_SPIENC_BYPASS_DISABLE);
#endif
	if (ret)
		return -1;

	//mtd_dump_buf(page_data, PAGE_TABLE_USE_SIZE);
	memcpy(pt, page_data, len);
	if (strncmp(pt->head.magic, "AICP", 4)) {
		pr_err("Page table magic check failed.\n");
		return -1;
	}
	sumval = calc_page_checksum(page_data, PAGE_TABLE_USE_SIZE);
	if (sumval != 0xFFFFFFFF) {
		pr_err("Page table in block %d checksum 0x%x verify failed.\n",
		       blkidx, sumval);
		return -1;
	}

	pr_debug("Page table verify is OK\n");
	return 0;
}

static s32 verify_image_page(struct aicupg_nand_spl *spl,
			     struct pt_nand_page_table *pt)
{
	u8 *page_data;
	s32 ret = 0, i;
	size_t retlen;
	loff_t offs;
	u32 sumval, cksum;
	u32 pa, slice_size;

	slice_size = spl->mtd->writesize;
	page_data = malloc(slice_size);
	if (!page_data) {
		pr_err("malloc page_data failed.\n");
		return -ENOMEM;
	}

	for (i = 1; i < pt->head.entry_cnt; i++) {
		if (pt->head.entry_cnt < PAGE_TABLE_MAX_ENTRY) {
			pa = pt->entry[i].pageaddr[0];
			cksum = pt->entry[i].checksum;
		} else {
			pa = pt->entry[i % PAGE_TABLE_MAX_ENTRY].pageaddr[1];
			cksum = pt->entry[i % PAGE_TABLE_MAX_ENTRY].checksum;
		}
		if (pa == SPL_INVALID_PAGE_ADDR)
			continue;
		offs = pa * spl->mtd->writesize;
		ret = mtd_read(spl->mtd, offs, slice_size, &retlen, page_data);
		if (ret) {
			pr_err("Read page %d, pa 0x%x failed. ret %d\n", i, pa,
			       ret);
			ret = -1;
			goto out;
		}
		sumval = calc_page_checksum(page_data, slice_size);
		sumval += ~cksum;
		if (sumval != 0xFFFFFFFF) {
			pr_err("Page %d, pa 0x%x checksum 0x%x is wrong.\n", i,
			       pa, sumval);
			ret = -1;
			goto out;
		}
	}

	pr_debug("SPL image verify is OK\n");
out:
	if (page_data)
		free(page_data);
	return ret;
}

static s32 nand_fwc_spl_image_verify(struct aicupg_nand_spl *spl)
{
	struct pt_nand_page_table *pt = NULL;
	u32 blkidx;
	s32 ret;

	pt = malloc(PAGE_TABLE_USE_SIZE);
	pr_debug("Verifying SPL image data...\n");
	blkidx = spl->spl_blocks[0];
	if (blkidx == SPL_INVALID_BLOCK_IDX) {
		ret = -1;
		goto out;
	}
	ret = verify_page_table(spl, blkidx, pt, sizeof(*pt));
	if (ret) {
		pr_err("Page table in block %d is bad\n", blkidx);
		ret = -1;
		goto out;
	} else {
		pr_info("Page table in block %d is good\n", blkidx);
	}

	ret = verify_image_page(spl, pt);
out:
#ifdef CONFIG_ARTINCHIP_SPIENC
	spi_enc_tweak_select(AIC_SPIENC_USER_TWEAK);
#endif
	if (pt)
		free(pt);
	return ret;
}

s32 nand_fwc_spl_prepare(struct fwc_info *fwc)
{
	struct aicupg_nand_priv *priv;
	struct aicupg_nand_spl *spl;
	struct mtd_info *mtd;
	s32 ret;

	priv = (struct aicupg_nand_priv *)fwc->priv;
	if (!priv)
		return -EINVAL;

	if (!priv->mtds[0]) {
		pr_err("MTD is NULL\n");
		return -EINVAL;
	}
	/* Should operate the NAND device, not mtd partition */
	mtd = priv->mtds[0]->parent;
	if (!mtd) {
		pr_err("mtd0 %s, mtd 0x%lx\n", priv->mtds[0]->name,
		       (unsigned long)mtd);
		pr_err("%s, MTD device is NULL.\n", __func__);
		return -EINVAL;
	}

	spl = &g_nand_spl;

	if (spl->image_buf)
		free(spl->image_buf);
	memset(spl, 0, sizeof(struct aicupg_nand_spl));
	spl->mtd = mtd;
	spl->buf_size = ROUNDUP(fwc->meta.size, fwc->block_size);

	spl->image_buf = malloc(spl->buf_size);
	if (!spl->image_buf) {
		pr_err("Malloc SPL image buffer(%d) failed.\n",
		       spl->buf_size);
		return -ENOMEM;
	}
	memset(spl->image_buf, 0xFF, spl->buf_size);

	ret = nand_spl_get_good_blocks(spl);
	if (ret) {
		pr_err("No good blocks for SPL.\n");
		return -1;
	}

	ret = nand_spl_erase_image_blocks(spl);
	if (ret) {
		pr_err("spl erase image block failed.\n");
		return -1;
	}
#ifdef CONFIG_ARTINCHIP_SPIENC
	spi_enc_tweak_select(AIC_SPIENC_HW_TWEAK);
#endif
	return 0;
}

/*
 * Only write to RAM buffer, and begin to program NAND blocks when rx is
 * finished.
 */
s32 nand_fwc_spl_writer(struct fwc_info *fwc, u8 *buf, s32 len)
{
	struct aicupg_nand_spl *spl = &g_nand_spl;
	s32 ret;
	u8 *dst;

	if (spl->rx_size + len > spl->buf_size)
		return 0;
	dst = spl->image_buf + spl->rx_size;
	memcpy(dst, buf, len);
	spl->rx_size += len;

	if (spl->rx_size >= fwc->meta.size) {
		/* SPL image rx is finished, start to program */
		ret = nand_fwc_spl_program(fwc, spl);
		if (ret)
			return 0;
		ret = nand_fwc_spl_image_verify(spl);
		if (ret)
			return 0;
	}

	return len;
}


static int do_nand_writespl(struct cmd_tbl *cmdtp, int flag, int argc,
			     char *const argv[])
{
	unsigned long addr, len;
	struct fwc_info fwc;
	struct aicupg_nand_priv *priv;
	int ret = 0;

	if (argc < 3)
		return CMD_RET_USAGE;

	addr = hextoul(argv[1], NULL);
	len = hextoul(argv[2], NULL);

	priv = malloc(sizeof(struct aicupg_nand_priv));
	if (!priv) {
		pr_err("Out of memory, malloc failed.\n");
		ret = -1;
		goto out;
	}
	memset(priv, 0, sizeof(struct aicupg_nand_priv));
	priv->mtds[0] = get_mtd_device(NULL, 1);
	if (!priv->mtds[0]) {
		pr_err("Get MTD partition failed.\n");
		ret = -1;
		goto out;
	}
	fwc.meta.size = len;
	fwc.block_size = priv->mtds[0]->writesize;
	fwc.priv = priv;

	nand_fwc_spl_prepare(&fwc);
	nand_fwc_spl_writer(&fwc, (void *)addr, len);

out:
	if (priv)
		free(priv);
	return 0;
}

U_BOOT_CMD(nand_writespl, 3, 0, do_nand_writespl,
	"ArtInChip write SPL command for NAND",
	"nand_writespl <hex spl ram addr> <hex data len>\n"
);
