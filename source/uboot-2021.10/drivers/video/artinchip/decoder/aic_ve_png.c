//SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2022-2026 ArtInChip Technology Co.,Ltd
 */

#include <common.h>
#include <asm/io.h>
#include <dm.h>
#include <dm/device.h>
#include <dm/uclass-internal.h>
#include <dm/device_compat.h>
#include <cpu_func.h>
#include <asm/cache.h>
#include <cache.h>
#include <video.h>
#include <linux/iopoll.h>
#include <artinchip_ve.h>

#define SHOW_TAG(a, b, c, d)	((a) | ((b) << 8) | ((c) << 16) | ((unsigned)(d) << 24))
#define ALIGN_1024B(x)		(((x) + (1023)) & ~(1023))
#define ALIGN_64B(x)		(((x) + (63)) & ~(63))
#define PAL_BUF_SIZE		(1024)
#define LZ77_BUF_SIZE		(32 * 1024)

/* color type */
#define PNG_COLOR_MASK_PALETTE	1
#define PNG_COLOR_MASK_COLOR	2
#define PNG_COLOR_MASK_ALPHA	4
#define PNG_COLOR_TYPE_GRAY	0
#define PNG_COLOR_TYPE_PALETTE    (PNG_COLOR_MASK_COLOR | PNG_COLOR_MASK_PALETTE)
#define PNG_COLOR_TYPE_RGB        (PNG_COLOR_MASK_COLOR)
#define PNG_COLOR_TYPE_RGB_ALPHA  (PNG_COLOR_MASK_COLOR | PNG_COLOR_MASK_ALPHA)
#define PNG_COLOR_TYPE_GRAY_ALPHA (PNG_COLOR_MASK_ALPHA)

/* output type */
#define ARGB8888   0
#define ABGR8888   1
#define RGBA8888   2
#define BGRA8888   3
#define RGB888     4
#define BGR888     5

#define write_reg_u32(a, v)	writel((v), (void __iomem *)(a))
#define read_reg_u32(a)		readl((void __iomem *)(a))

void *g_fallback_buf;
unsigned int g_fallback_size;



#define VE_IS_V1()	(g_ve_inflate_base == 0xC00)
#define VE_IS_V5()	(g_ve_inflate_base != 0xC00)

#define PNG_INFLATE_INT_OFF	0x00
#define PNG_STATUS_OFF		0x04
#define PNG_START_OFF		0x08
#define PNG_CTRL_OFF		0x10
#define PNG_SIZE_OFF		0x14
#define PNG_STRIDE_OFF		0x18
#define PNG_FORMAT_OFF		0x1C
#define PNG_BS_START_OFF	0x20
#define PNG_BS_END_OFF		0x24
#define PNG_BS_OFFSET_OFF	0x28
#define PNG_BS_LENGTH_OFF	0x2C
#define PNG_OUTPUT_BUF_OFF	0x30
#define PNG_BS_VALID_OFF	0x48
#define PNG_OUTPUT_LEN_OFF	0x34
#define PNG_LZ77_OFF		0x40
#define PNG_FILTER_OFF		0x44
#define PNG_PALETTE_OFF		0x4C

#define PNG_REG(r)	(VE_INFLATE_REG(r))

struct png_ctx {
	int width;
	int height;
	int color_type;
	unsigned int output_format;
	unsigned int palette[256];
	unsigned char *buf_start;
	unsigned char *ptr;
	int length;
};

static inline int format_pixel_byte(int format)
{
	switch (format) {
	case ARGB8888:
	case ABGR8888:
	case RGBA8888:
	case BGRA8888:
		return 4;
	case RGB888:
		return 3;
	default:
		break;
	};

	return 3;
}

static unsigned int get_byte(struct png_ctx *ctx)
{
	unsigned char *buf = ctx->ptr;

	ctx->ptr += 1;
	return (unsigned int)buf[0];
}

static unsigned int get_be32(struct png_ctx *ctx)
{
	unsigned char *buf = ctx->ptr;

	ctx->ptr += 4;
	return ((unsigned int)buf[0] << 24) | ((unsigned int)buf[1] << 16) |
		((unsigned int)buf[2] << 8) | (unsigned int)buf[3];
}

static unsigned int get_le32(struct png_ctx *ctx)
{
	unsigned char *buf = ctx->ptr;

	ctx->ptr += 4;
	return ((unsigned int)buf[3] << 24) | ((unsigned int)buf[2] << 16) |
		((unsigned int)buf[1] << 8) | (unsigned int)buf[0];
}

static void skip_bytes(struct png_ctx *ctx, int n)
{
	ctx->ptr += n;
}

static int get_left_byte(struct png_ctx *ctx)
{
	return ctx->length - (ctx->ptr - ctx->buf_start);
}

static int decode_ihdr(struct png_ctx *ctx, int length)
{
	pr_debug("%x %x %x %x", ctx->ptr[0], ctx->ptr[1], ctx->ptr[2], ctx->ptr[3]);
	ctx->width = get_be32(ctx);
	ctx->height = get_be32(ctx);

	int bit_depth = get_byte(ctx);

	ctx->color_type = get_byte(ctx);
	pr_debug("width: %d, height: %d, color: %d, bit_depth: %d\n",
		ctx->width, ctx->height, ctx->color_type, bit_depth);

	/* compreesion type */
	get_byte(ctx);

	/* filter type */
	get_byte(ctx);

	/* interlaced type */
	if (get_byte(ctx)) {
		pr_err("Don't support interlaced type\n");
		return -1;
	}

	/* crc */
	skip_bytes(ctx, 4);
	return 0;
}

static int decode_plte(struct png_ctx *ctx, int length)
{
	int i, r, g, b;
	int n = length / 3;

	for (i = 0; i < n; i++) {
		r = get_byte(ctx);
		g = get_byte(ctx);
		b = get_byte(ctx);
		ctx->palette[i] = (0xFFU << 24) | (r << 16) | (g << 8) | b;
	}

	for (; i < 256; i++)
		ctx->palette[i] = (0xFFU << 24);

	/* crc */
	skip_bytes(ctx, 4);
	return 0;
}

static void config_ve_top(unsigned long reg_base)
{
	u32 val;

	val = read_reg_u32(reg_base + 0xFC);
	g_ve_inflate_base = val ? 0x100 : 0xC00;

	write_reg_u32(reg_base + VE_CLK_REG, VE_CLK_BIT_EN);
	write_reg_u32(reg_base + VE_RST_REG, RST_PNG_PIC_MODULE);

	/* Bits[31:16] read back as 1 while the reset is still asserted */
	readl_poll_sleep_timeout((void *)(reg_base + VE_RST_REG), val,
				 (val >> 16) == 0, 1, 10);

	write_reg_u32(reg_base + VE_INIT_REG, VE_INIT_BIT_EN);
	write_reg_u32(reg_base + VE_PNG_EN_REG, VE_PNG_BIT_EN);
}

static int config_output_info(struct udevice *dev, struct png_ctx *ctx)
{
	unsigned long reg_base = dev_read_addr(dev);
	struct udevice *vdev;
	uintptr_t out_buf;
	uchar *dst_buf;
	unsigned int stride, out_len;
	unsigned int bpp = format_pixel_byte(ctx->output_format);
	int ret, x, y, bpix;

	/* Try framebuffer first; fall back to temp buffer if no display */
	ret = uclass_first_device(UCLASS_VIDEO, &vdev);
	if (!ret) {
		struct video_priv *uc_priv = dev_get_uclass_priv(vdev);

		if (uc_priv && uc_priv->fb &&
		    ctx->width <= uc_priv->xsize &&
		    ctx->height <= uc_priv->ysize) {
			x = (uc_priv->xsize - ctx->width) / 2;
			y = (uc_priv->ysize - ctx->height) / 2;
			bpix = uc_priv->line_length / uc_priv->xsize;
			dst_buf = (uchar *)(uc_priv->fb +
					y * uc_priv->line_length + x * bpix);
			stride  = uc_priv->line_length;
			out_buf = (uintptr_t)dst_buf;
			out_len = uc_priv->fb_size;
			goto config_regs;
		}
	}

	unsigned int buf_size = ctx->width * ctx->height * bpp + 0x100000;
	void *tmp = memalign(DECODE_ALIGN, buf_size);

	if (!tmp) {
		pr_err("Failed to alloc temp output buffer\n");
		return -ENOMEM;
	}
	flush_dcache_range((uintptr_t)tmp, (uintptr_t)tmp + buf_size);
	g_fallback_buf  = tmp;
	g_fallback_size = buf_size;
	stride  = ctx->width * bpp;
	out_buf = (uintptr_t)tmp;
	out_len = VE_IS_V1() ? stride * ctx->height + 0x100000
				    : out_buf + stride * ctx->height;

config_regs:
	write_reg_u32(reg_base + PNG_REG(PNG_FORMAT_OFF), ctx->output_format);
	write_reg_u32(reg_base + PNG_REG(PNG_STRIDE_OFF), stride);
	write_reg_u32(reg_base + PNG_REG(PNG_OUTPUT_BUF_OFF), out_buf);
	write_reg_u32(reg_base + PNG_REG(PNG_OUTPUT_LEN_OFF), out_len);
	return 0;
}

static int get_output_format(void)
{
	struct video_priv *uc_priv;
	struct udevice *vdev;
	unsigned int bpix, format;
	int ret;

	ret = uclass_first_device(UCLASS_VIDEO, &vdev);
	if (ret) {
		pr_err("Failed to find aicfb udevice\n");
		return ret;
	}
	uc_priv = dev_get_uclass_priv(vdev);

	bpix = uc_priv->line_length / uc_priv->xsize;

	switch (bpix) {
	case 4:
		format = ARGB8888;
		break;
	case 3:
		format = RGB888;
		break;
	default:
		format = ARGB8888;
		break;
	};
	return format;
}

static int decode_idat(struct udevice *dev, struct png_ctx *ctx, int length)
{
	unsigned long reg_base = dev_read_addr(dev);
	int offset = ctx->ptr - ctx->buf_start + 2;
	int left_len = ctx->length - offset;
	void *lz77_buf = NULL, *filter_buf = NULL, *pal_buf = NULL;
	uintptr_t input_start, input_end, filter_buf_len;
	unsigned int status;
	int output_format;
	int ret = -1;

	lz77_buf = memalign(DECODE_ALIGN, LZ77_BUF_SIZE);
	if (!lz77_buf) {
		pr_err("failed to alloc lz77_buf\n");
		goto out;
	}
	flush_dcache_range((uintptr_t)lz77_buf,
			   (uintptr_t)lz77_buf + LZ77_BUF_SIZE);

	flush_dcache_range((uintptr_t)ctx->buf_start,
			   (uintptr_t)ctx->buf_start + ALIGN_1024B(ctx->length));

	output_format = get_output_format();
	if (output_format < 0)
		output_format = ARGB8888;  /* no display — default to ARGB8888 */
	ctx->output_format = output_format;

	filter_buf_len = ALIGN_64B(ctx->width * format_pixel_byte(output_format));
	filter_buf = memalign(DECODE_ALIGN, filter_buf_len);
	if (!filter_buf) {
		pr_err("failed to alloc filter_buf\n");
		goto out;
	}
	flush_dcache_range((uintptr_t)filter_buf,
			   (uintptr_t)filter_buf + filter_buf_len);

	if (ctx->color_type == PNG_COLOR_TYPE_PALETTE) {
		pal_buf = memalign(DECODE_ALIGN, PAL_BUF_SIZE);
		if (!pal_buf) {
			pr_err("failed to alloc pal_buf\n");
			goto out;
		}
	}

	config_ve_top(reg_base);

	write_reg_u32(reg_base + PNG_REG(PNG_CTRL_OFF), (ctx->color_type << 8) | 1);
	write_reg_u32(reg_base + PNG_REG(PNG_SIZE_OFF), (ctx->height << 16) | ctx->width);

	if (config_output_info(dev, ctx))
		goto out;

	write_reg_u32(reg_base + PNG_REG(PNG_LZ77_OFF), (uintptr_t)lz77_buf);
	write_reg_u32(reg_base + PNG_REG(PNG_FILTER_OFF), (uintptr_t)filter_buf);
	if (ctx->color_type == PNG_COLOR_TYPE_PALETTE) {
		memcpy(pal_buf, ctx->palette, PAL_BUF_SIZE);
		flush_dcache_range((uintptr_t)pal_buf, (uintptr_t)pal_buf + PAL_BUF_SIZE);
		write_reg_u32(reg_base + PNG_REG(PNG_PALETTE_OFF), (uintptr_t)pal_buf);
	}

	write_reg_u32(reg_base + PNG_REG(PNG_INFLATE_INT_OFF), 15);
	write_reg_u32(reg_base + PNG_REG(PNG_STATUS_OFF), 15);
	write_reg_u32(reg_base + PNG_REG(PNG_START_OFF), 1);

	input_start = (uintptr_t)ctx->buf_start;
	input_end = input_start + ALIGN_1024B(ctx->length) - 1;

	write_reg_u32(reg_base + PNG_REG(PNG_BS_START_OFF), input_start);
	write_reg_u32(reg_base + PNG_REG(PNG_BS_END_OFF), input_end);
	write_reg_u32(reg_base + PNG_REG(PNG_BS_OFFSET_OFF), offset * 8);
	write_reg_u32(reg_base + PNG_REG(PNG_BS_LENGTH_OFF), left_len * 8);
	write_reg_u32(reg_base + PNG_REG(PNG_BS_VALID_OFF), 0x80000003);

	status = 0;
	ret = readl_poll_timeout((void *)(reg_base + PNG_REG(PNG_STATUS_OFF)),
			status, status & 0x7, 1000 * 100);
	if (ret) {
		pr_err("VE PNG decode timeout, status: %08x = "
		       "finish=%u err=%u bitrq=%u over=%u ovfl=%u\n",
		       status,
		       (status>>0)&1, (status>>1)&1,
		       (status>>2)&1, (status>>3)&1,
		       (status>>4)&1);
		goto out;
	}

	if ((status & 0x2) == 2) {
		ret = -1;
		pr_err("PNG decode error, status: %08x = "
		       "finish=%u err=%u bitrq=%u over=%u ovfl=%u "
		       "hdr=%u ccl=%u cl=%u lz77=%u rdma=%u wdma=%u dctrl=%u\n",
		       status,
		       (status>>0)&1, (status>>1)&1,
		       (status>>2)&1, (status>>3)&1,
		       (status>>4)&1, (status>>5)&7,
		       (status>>8)&1, (status>>9)&3,
		       (status>>11)&0xf, (status>>15)&0xf,
		       (status>>19)&7, (status>>22)&1);
		goto out;
	} else if ((status & 0x1) != 1) {
		ret = -1;
		pr_err("png bit request, not support now\n");
		goto out;
	}

out:
	if (lz77_buf)
		free(lz77_buf);
	if (filter_buf)
		free(filter_buf);
	if (pal_buf)
		free(pal_buf);

	return ret;
}

static int decode_png(struct udevice *dev, struct png_ctx *ctx,
			unsigned char *buf, int len)
{
	int chunk_len;
	int chunk_tag;
	int ret;

	ctx->ptr = buf;
	ctx->buf_start = buf;
	ctx->length = len;

	/* signature */
	skip_bytes(ctx, 8);

	while (get_left_byte(ctx)) {
		chunk_len = get_be32(ctx);
		chunk_tag = get_le32(ctx);

		pr_debug("chunk_tag: %08x, offset: %ld \n",
				chunk_tag, ctx->ptr - ctx->buf_start);
		switch (chunk_tag) {
		case SHOW_TAG('I', 'H', 'D', 'R'):
			ret = decode_ihdr(ctx, chunk_len);
			if (ret) {
				pr_err("Don't support PNG type\n");
				return ret;
			}
			break;
		case SHOW_TAG('I', 'D', 'A', 'T'):
			ret = decode_idat(dev, ctx, chunk_len);
			return ret;
		case SHOW_TAG('P', 'L', 'T', 'E'):
			decode_plte(ctx, chunk_len);
			break;
		default:
			skip_bytes(ctx, chunk_len + 4);
			break;
		}
	}

	return 0;
}

int __png_decode(struct udevice *dev, void *src, unsigned int size)
{
	struct png_ctx ctx;

	memset(&ctx, 0, sizeof(struct png_ctx));

	return decode_png(dev, &ctx, src, size);
}
