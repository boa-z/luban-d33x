// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2021-2026 ArtInChip Technology Co., Ltd
 * Author: Junlong Chen <junlong.chen@artinchip.com>
 */

#include <common.h>
#include <command.h>
#include <console.h>
#include <asm/arch/boot_param.h>
#include <linux/io.h>
#include <mmc.h>
#include <mtd.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/partitions.h>
#include <ubi_uboot.h>
#include <nand.h>
#include <spi.h>
#include <spi_flash.h>
#include <dm/device-internal.h>
#include <linux/libfdt.h>
#include <part.h>
#include <malloc.h>
#include <memalign.h>
#ifdef CONFIG_NAND_BBT_MANAGE
#include <linux/mtd/spinand.h>
#endif
#include <cpu_func.h>
#include <linux/delay.h>
#define CMD_MAX_SIZE 128

#define AIC_IMAGE_MAGIC 0x20434941	/* Magic is 'AIC ' */
struct image_header {
	/* Magic value, should be "AIC " */
	u32 magic;
	/* Image checksum value */
	u32 checksum;
	/* Image header version */
	u32 head_ver;
	/* Image size from start to end */
	u32 image_len;
	/* Fireware's version information: Anti-rollback version counter */
	u8  fwver_counter;
	u8  fwver_revision;
	u8  fwver_minor;
	u8  fwver_major;
	/* Loader binary's length */
	u32 loader_len;
	/* Loader should be loaded this address */
	u32 load_address;
	/* Loader's entry point */
	u32 entry_point;
	/* If Loader is signed by RSA, then specify the algorithm here */
	u32 sign_algo;
	/* If loader is encrypted, then specify the algorithm here */
	u32 encrypt_algo;
	/* The position of signature, offset from image start */
	u32 sign_data_offset;
	/* The length of signature */
	u32 sign_data_len;
	/* The position of public key used when sign this firmware, offset from
	 * image head. */
	u32 sign_key_offset;
	/* The public key length */
	u32 sign_key_len;
	/* If encryption algorithm is AES-CBC, then IV is required. */
	u32 iv_data_offset;
	/* The IV data length */
	u32 iv_data_len;
	/* Resource data offset, the resource content is image private data
	 * BROM don't care what is it.
	 */
	u32 priv_data_offset;
	/* Resource data length */
	u32 priv_data_len;
	u32 pbp_data_offset;
	/* Resource data length */
	u32 pbp_data_len;
	/* Padding header, make it is fit to 2048 bytes. */
	u8 padding[4016];
};

#define PRCM			0x08020000U
#define R_CPU_CLK_CFG		(void *)(PRCM + 0x180U)
#define R_CPU_ENTRY_ADDR	(void *)(PRCM + 0x184U)
#define PRCM_REG_WR_CFG		(void *)(PRCM + 0xFE8)
#define R_CPU_AICKEY		(0x180 | (0xA1CU << 20))

#define CPU_CLK_SEL		(0x1U << 8)
#define CPU_CLK_EN		(0x1U << 16)
#define CPU_RSTN		(0x1U << 24)

#define MMC_BLOCK_SIZE 512
#define LOADKNL_ARGS_MAX 4
#define CMD_MAX_SIZE 128
#define HEAD_DATA_SIZE 0x1000

static unsigned long addr = 0x80040000;

static void coprocessor_wake_up(char *cpu)
{
	u32 val = 0;

	pr_info("%s entry: 0x%lx\n", cpu, addr);
	/* set the reset entry address */
	writel(addr, R_CPU_ENTRY_ADDR);

	/* disable first */
	val = readl(R_CPU_CLK_CFG);
	val &= ~CPU_CLK_EN;
	val &= ~CPU_RSTN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);

	/* enable it */
	val = readl(R_CPU_CLK_CFG);
	val |= CPU_CLK_EN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);
	mdelay(1);

	/* reset it */
	val |= CPU_RSTN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);
}

static s32 image_verify_magic(u8 *fw_base, u32 magic)
{
	u32 fw_magic;

	memcpy(&fw_magic, fw_base, 4);
	if (fw_magic == magic)
		return 0;
	return -1;
}

static u32 image_verify_checksum(u8 *buf, u32 size)
{
	u32 i, val, sum, rest, cnt;
	u8 *p;
	u32 *p32, *pe32;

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
		pe32 = p32 + cnt;
		while (p32 < pe32) {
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

	if ((sum + 1) != 0) {
		pr_err("%s failed, sum is 0x%X\n", __func__, sum);
		return -1;
	}
	pr_debug("%s OK, sum is 0x%X\n", __func__, sum);
	return 0;
}

/*
 * Load image from partition
 * e.g.:
 * loadco mmc 0 sp
 */
#ifdef CONFIG_CMD_MMC
static int load_from_mmc_partition(int argc, char *const argv[])
{
	char *part;
	unsigned long imgsize, bcnt, start, time, flush_start;
	struct blk_desc *desc;
	struct disk_partition part_info;
	struct mmc *mmc;
	int devnum, ret;
	u32 n;
	u8 *head, *buf;

	if (argc != 3)
		return CMD_RET_USAGE;
	ret = 0;
	devnum = simple_strtoull(argv[1], NULL, 0);
	part = argv[2];
	pr_info("\n[%s]: start to load %s image.\n", __func__, part);

	ret = blk_get_device_by_str(argv[0], argv[1], &desc);
	if (ret < 0) {
		pr_err("%s, line %d: failed to get blk dev.\n", __func__, __LINE__);
		return CMD_RET_FAILURE;
	}
	ret = part_get_info_by_name(desc, part, &part_info);
	if (ret < 0) {
		pr_err("%s, line %d: failed to get part.\n", __func__, __LINE__);
		return CMD_RET_FAILURE;
	}

	start = part_info.start;
	mmc = find_mmc_device(devnum);
	if (!mmc) {
		pr_err("no mmc device at slot %x\n", devnum);
		return CMD_RET_FAILURE;
	}
	if (mmc_init(mmc)) {
		pr_err("Failed to init mmc\n");
		return CMD_RET_FAILURE;
	}
	head = (char *)malloc(HEAD_DATA_SIZE);
	if (!head) {
		pr_err("%s: failed to malloc buffer.\n", __func__);
		ret = -1;
		goto out;
	}
	/* Read first LBA to get itb head */
	bcnt = 1;
	n = blk_dread(desc, start, bcnt, (void *)head);
	if (n != bcnt) {
		pr_err("Failed to read first data of kernel partition\n");
		ret = -1;
		goto out;
	}

	/* The supported image types are itb and aic */
	if (!image_verify_magic(head, AIC_IMAGE_MAGIC)) {
		addr = ((struct image_header *)head)->entry_point;
		imgsize = ((struct image_header *)head)->image_len;
		buf = (u8 *)(uintptr_t)((struct image_header *)head)->load_address;
	} else if (!fdt_check_header(head)) {
		pr_err("Itb image is not currently supported !!!");
		ret = -1;
		goto out;
	} else {
		pr_err("image_verify_magic failed\n");
		ret = -1;
		goto out;
	}

	bcnt = imgsize / MMC_BLOCK_SIZE + 1;
	time = get_timer(0);
	n = blk_dread(desc, start, bcnt, (void *)buf);
	if (n != bcnt) {
		pr_err("Failed to read the rest of kernel partition\n");
		ret = -1;
		goto out;
	}
	time = get_timer(time);

	if (bcnt && time) {
		unsigned long rdsiz, n, d, speed_int, speed_pnt;

		rdsiz = bcnt * part_info.blksz;
		n = rdsiz * 1000;
		d = time * 1024 * 1024;
		speed_int =  n / d;
		speed_pnt = n * 100 / d - speed_int * 100;
		pr_info("Read %s speed: %lu.%lu MB/s (%lu / %lu ms)\n",
			argv[2], speed_int, speed_pnt, rdsiz, time);
	}

	ret = image_verify_checksum((u8 *)buf, imgsize);
	if (ret)
		goto out;

	/*
	 * The R-CPU is another bus master and fetches the image from DDR:
	 * flush it out of the CPU cache, otherwise it may execute stale data.
	 * Align the start down to a cache line before flushing.
	 */
	flush_start = (unsigned long)buf & ~(ARCH_DMA_MINALIGN - 1);
	flush_dcache_range(flush_start,
			   ALIGN((unsigned long)buf + imgsize, ARCH_DMA_MINALIGN));

out:
	if (head)
		free(head);
	return ret;
}
#endif

#ifdef CONFIG_CMD_MTD
/*
 * Load image from partition
 * e.g.:
 * loadco mtd sp
 */
static int load_from_mtd_partition(int argc, char *const argv[])
{
	char *cmdbuf, *part;
	unsigned long size, start, time, buf;
	int ret;
	u8 *head;
	u32 stop, load_offset;

	if (argc != 2)
		return CMD_RET_USAGE;
	part = argv[1];
	pr_info("\nLoad %s image ...\n", part);
	cmdbuf = (char *)malloc(CMD_MAX_SIZE);
	head = (char *)malloc(HEAD_DATA_SIZE);
	if (!cmdbuf || !head) {
		pr_err("%s: failed to malloc buffer.\n", __func__);
		ret = CMD_RET_FAILURE;
		goto out;
	}

	/* Read first 4KB to get the total length */
	start = 0;
	memset(cmdbuf, 0, CMD_MAX_SIZE);
	snprintf(cmdbuf, CMD_MAX_SIZE, "mtd read %s 0x%x 0x%lx 0x%x", part,
		 (u32)(uintptr_t)head, start, HEAD_DATA_SIZE);

	pr_debug("cmdbuf: %s\n", cmdbuf);
	ret = run_command(cmdbuf, 0);
	if (ret) {
		pr_err("Failed to read first data of %s partition\n", argv[1]);
		goto out;
	}

	/* The supported image types are itb and aic */
	if (!image_verify_magic(head, AIC_IMAGE_MAGIC)) {
		addr = ((struct image_header *)head)->entry_point;
		size = ((struct image_header *)head)->image_len;
		buf = ((struct image_header *)head)->load_address;
		load_offset = 0;
	} else if (!fdt_check_header(head)) {
		pr_err("Itb image is not currently supported !!!");
		ret = -1;
		goto out;
	} else {
		pr_err("image_verify_magic failed\n");
		ret = -1;
		goto out;
	}

	memset(cmdbuf, 0, CMD_MAX_SIZE);
	if (size) {
		/* Read the rest data of kernel image */
		start = load_offset;
		snprintf(cmdbuf, CMD_MAX_SIZE, "mtd read %s 0x%lx 0x%lx 0x%lx",
			 part, buf + load_offset, start, size);
	} else {
		/*
		 * Unknown size, read the whole partition
		 */
		snprintf(cmdbuf, CMD_MAX_SIZE, "mtd read 0x%lx %s", buf, part);
	}

	time = get_timer(0);
	pr_debug("cmdbuf: %s\n", cmdbuf);
	ret = run_command(cmdbuf, 0);
	if (ret) {
		pr_err("Failed to read the rest of kernel partition\n");
		goto out;
	}
	time = get_timer(time);
	if (size && time) {
		unsigned long rdsiz, n, d, speed_int, speed_pnt;

		rdsiz = size - start;
		n = rdsiz * 1000;
		d = time * 1024 * 1024;
		speed_int =  n / d;
		speed_pnt = n * 100 / d - speed_int * 100;
		pr_info("Read %s speed: %lu.%lu MB/s (%lu / %lu ms)\n",
			argv[1], speed_int, speed_pnt, rdsiz, time);
	}

	ret = image_verify_checksum((u8 *)buf, size);
	if (ret)
		goto out;

	stop = ALIGN(buf + size, ARCH_DMA_MINALIGN);
	flush_dcache_range(buf, stop);
out:
	if (cmdbuf)
		free(cmdbuf);
	if (head)
		free(head);
	return ret;
}
#endif

int do_loadco(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	int ret = CMD_RET_USAGE;


	if (argc > LOADKNL_ARGS_MAX)
		return CMD_RET_USAGE;

	if (!argv || argv[1] == NULL)
		return CMD_RET_USAGE;

#ifdef CONFIG_CMD_MMC
	if (!strncmp(argv[1], "mmc", sizeof("mmc")))
		ret = load_from_mmc_partition(argc - 1, &argv[1]);
#endif
#ifdef CONFIG_CMD_MTD
	if (!strncmp(argv[1], "mtd", sizeof("mtd")))
		ret = load_from_mtd_partition(argc - 1, &argv[1]);
#endif

	if (ret)
		pr_err("Load %s image from %s failed.\n", argv[2], argv[1]);
	return ret;
}

int do_bootco(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	if (argc > 2)
		return CMD_RET_USAGE;

	if (!argv || argv[1] == NULL)
		return CMD_RET_USAGE;

	coprocessor_wake_up(argv[1]);

	return 0;
}

#ifndef CONFIG_SPL_BUILD
U_BOOT_CMD(loadco, LOADKNL_ARGS_MAX, 0, do_loadco,
	"load coprocessor image from partition",
	"[devtype] [devnum] [partition]\n"
	"  - devtype: should be mmc, mtd\n"
	"  - devnum: should be 0 or 1 when devtype is mmc\n"
	"  - partition: partition to store r_cpu\n"
	"e.g.\n"
	"loadco mmc 0 r_cpu\n"
	"loadco mtd r_cpu\n"
);

U_BOOT_CMD(bootco, 2, 0, do_bootco,
	"boot coprocessor after loading coprocessor",
	"e.g.\n"
	"bootco r_cpu\n"
);
#endif

/*
 * R-CPU boot from the kernel FIT.
 *
 * SPL uses it in falcon mode (spl_artinchip_start_r_cpu()), U-Boot proper
 * exposes it as the bootco_fit command.
 */
#if !defined(CONFIG_SPL_BUILD) || defined(CONFIG_SPL_OS_BOOT)
/*
 * Address of the FIT which carries the R-CPU images. Precedence:
 *   1. the address given on the bootco_fit command line,
 *   2. the buffer SPL read the FIT into, reported by
 *      spl_fit_note_load_buffer() (that is the SPL malloc pool when it is
 *      large enough for the whole image),
 *   3. the configured CONFIG_SPL_LOAD_FIT_ADDRESS.
 */
static void *spl_fit_buf;
static const void *spl_fit_addr_arg;

static const void *spl_artinchip_get_fit(void)
{
	if (spl_fit_addr_arg)
		return spl_fit_addr_arg;

	if (spl_fit_buf)
		return spl_fit_buf;

	return (const void *)(uintptr_t)CONFIG_SPL_LOAD_FIT_ADDRESS;
}

static void spl_coprocessor_wake_up(u32 entry)
{
	u32 val = 0;

	/* set the reset entry address */
	writel(entry, R_CPU_ENTRY_ADDR);

	/* disable first */
	val = readl(R_CPU_CLK_CFG);
	val &= ~CPU_CLK_EN;
	val &= ~CPU_RSTN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);

	/* enable it */
	val = readl(R_CPU_CLK_CFG);
	val |= CPU_CLK_EN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);
	mdelay(1);

	/* reset it */
	val |= CPU_RSTN;
	writel(R_CPU_AICKEY, PRCM_REG_WR_CFG);
	writel(val, R_CPU_CLK_CFG);
}

/*
 * Extract the image node <name> (/images/<name>) from the kernel FIT
 * buffer and place it at its "load" address, which is read from the
 * FIT node property (kernel.its.dtsi is the single source of truth).
 * The R-CPU nodes are deliberately NOT referenced by the FIT
 * configuration, so the regular kernel boot flow stays untouched.
 * The image must carry the AIC header: its magic and checksum are
 * verified here right after the copy.
 *
 * Returns 0 on success, -1 if the FIT is not loaded yet (caller may
 * retry later), the image cannot be found/loaded, or the AIC header
 * verification fails. If load_addr is not NULL it receives the "load"
 * address of the image.
 */
static int spl_artinchip_load_fit_image(const char *name, u32 *load_addr)
{
	const void *fit, *data, *prop;
	char path[32];
	u32 load, size;
	u8 *head;
	int node, len;

	fit = spl_artinchip_get_fit();
	if (fdt_check_header(fit)) {
		/* FIT not loaded yet, retry on the next call */
		return -1;
	}

	snprintf(path, sizeof(path), "/images/%s", name);
	node = fdt_path_offset(fit, path);
	if (node < 0) {
		pr_err("Cannot find %s node in FIT\n", path);
		return -1;
	}
	data = fdt_getprop(fit, node, "data", &len);
	if (!data || len <= 0) {
		pr_err("Cannot get %s data from FIT\n", name);
		return -1;
	}
	prop = fdt_getprop(fit, node, "load", NULL);
	if (!prop) {
		pr_err("No load property in %s node\n", name);
		return -1;
	}
	load = fdt32_to_cpu(*(const fdt32_t *)prop);

	head = (u8 *)(uintptr_t)load;
	memcpy(head, data, len);
	flush_dcache_range((uintptr_t)head, ALIGN((uintptr_t)head + len, 64));

	/*
	 * Both the R-CPU and its PM companion images carry the AIC
	 * header, so verify magic and checksum right after loading,
	 * before any caller uses the image.
	 */
	if (image_verify_magic(head, AIC_IMAGE_MAGIC)) {
		pr_err("%s: image magic verify failed\n", name);
		return -1;
	}
	size = ((struct image_header *)head)->image_len;
	if (size > len) {
		pr_err("%s: bad image_len 0x%x > data size 0x%x\n",
		       name, size, len);
		return -1;
	}
	if (image_verify_checksum(head, size)) {
		pr_err("%s: image checksum verify failed\n", name);
		return -1;
	}

	if (load_addr)
		*load_addr = load;

	pr_info("Loaded %s to 0x%x, size 0x%x (len 0x%x)\n",
	       name, load, size, len);

	return 0;
}

/*
 * Load both R-CPU images from the FIT and wake the R-CPU up.
 */
static int spl_artinchip_boot_r_cpu(void)
{
	u32 entry, load;
	int ret;

	/*
	 * Load the R-CPU PM companion first. It is not started here:
	 * the R-CPU firmware will use it later. A missing/invalid PM
	 * image only warns, it must not block the R-CPU itself.
	 */
	ret = spl_artinchip_load_fit_image("r_cpu_pm", NULL);
	if (ret)
		pr_warn("Failed to load r_cpu_pm image\n");

	/*
	 * Load the R-CPU main image; the AIC header (magic/checksum)
	 * was already verified inside spl_artinchip_load_fit_image().
	 */
	if (spl_artinchip_load_fit_image("r_cpu", &load)) {
		pr_err("Failed to load r_cpu image\n");
		return -1;
	}
	entry = ((struct image_header *)(uintptr_t)load)->entry_point;

	spl_coprocessor_wake_up(entry);

	return 0;
}

#if defined(CONFIG_SPL_BUILD) && defined(CONFIG_SPL_OS_BOOT)
void spl_fit_note_load_buffer(void *buf)
{
	spl_fit_buf = buf;
}

/*
 * SPL falcon boot: start the R-CPU before the kernel.
 *
 * The R-CPU image is part of the kernel FIT ("loadables" node), loaded
 * by the FIT framework together with the kernel. Only the wake-up
 * sequence is needed here, performed in spl_board_prepare_for_linux()
 * after all images are loaded, so the R-CPU firmware cannot disturb
 * the SPL storage access anymore.
 */
int spl_artinchip_start_r_cpu(void)
{
	static int started;
	const void *fit;

	if (started)
		return 0;

	fit = spl_artinchip_get_fit();
	if (fdt_check_header(fit)) {
		/* FIT not loaded yet, retry on the next call */
		return -1;
	}

	if (spl_artinchip_boot_r_cpu())
		return -1;

	started = 1;

	return 0;
}
#endif /* CONFIG_SPL_BUILD && CONFIG_SPL_OS_BOOT */

#ifndef CONFIG_SPL_BUILD
/*
 * Load the R-CPU images from a FIT image and start the R-CPU.
 *
 * The FIT is taken, in order of precedence, from the address given on the
 * command line, from an mtd partition read on the fly, or from the buffer
 * SPL used / CONFIG_SPL_LOAD_FIT_ADDRESS (see spl_artinchip_get_fit()).
 * The R-CPU images live in the kernel FIT, so booting from the "kernel"
 * partition keeps them in sync with the kernel and avoids a dedicated
 * r_cpu partition.
 */
static int do_bootco_fit(struct cmd_tbl *cmdtp, int flag, int argc,
			 char *const argv[])
{
	char cmdbuf[CMD_MAX_SIZE];
	const void *fit;
	ulong addr;

	if (argc > 4)
		return CMD_RET_USAGE;

	if (argc >= 3 && !strncmp(argv[1], "mtd", sizeof("mtd"))) {
		addr = (argc == 4) ? simple_strtoul(argv[3], NULL, 16) :
				     CONFIG_SPL_LOAD_FIT_ADDRESS;
		snprintf(cmdbuf, sizeof(cmdbuf), "loadknl mtd %s 0x%lx",
			 argv[2], addr);
		if (run_command(cmdbuf, 0))
			return CMD_RET_FAILURE;

		spl_fit_addr_arg = (const void *)addr;
	} else if (argc == 2) {
		spl_fit_addr_arg = (const void *)simple_strtoul(argv[1], NULL, 16);
	} else {
		spl_fit_addr_arg = NULL;
	}

	fit = spl_artinchip_get_fit();
	if (fdt_check_header(fit)) {
		pr_err("No valid FIT at 0x%lx\n", (ulong)fit);
		return CMD_RET_FAILURE;
	}

	if (spl_artinchip_boot_r_cpu())
		return CMD_RET_FAILURE;

	return CMD_RET_SUCCESS;
}

U_BOOT_CMD(bootco_fit, 4, 0, do_bootco_fit,
	"boot R-CPU from a FIT image",
	"[fit_addr]\n"
	"  - fit_addr: address of a FIT image already in RAM\n"
	"mtd <partition> [addr]\n"
	"  - read the FIT from an mtd partition first, addr defaults to\n"
	"    CONFIG_SPL_LOAD_FIT_ADDRESS\n"
	"Without argument the FIT used by SPL is taken.\n"
	"e.g.\n"
	"bootco_fit\n"
	"bootco_fit 0x41800000\n"
	"bootco_fit mtd kernel\n"
);
#endif

#endif /* !CONFIG_SPL_BUILD || CONFIG_SPL_OS_BOOT */
