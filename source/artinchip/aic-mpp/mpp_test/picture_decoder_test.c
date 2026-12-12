/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <qi.xu@artinchip.com>
 *   Desc: jpeg/png decode demo
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <malloc.h>
#include <pthread.h>
#include <errno.h>
#include <dirent.h>

#include <linux/types.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <semaphore.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

#include <video/artinchip_fb.h>
#include <video/artinchip_ge.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>

#include "mpp_ge.h"
#include "mpp_decoder.h"
#include "mpp_log.h"
#include <strings.h>
#include "aic_render.h"

#define STREQ(s, lit) (strncmp(s, lit, sizeof(lit)-1) == 0 && (s)[sizeof(lit)-1] == '\0')
#define FMT_ENTRY(s, fmt) { s, sizeof(s), fmt }

/* the decoder reports "not ready yet" with a positive code: wait up to 100ms */
#define DEC_RETRY_MAX		(100)
#define DEC_RETRY_DELAY_US	(1000)

static const struct fmt_entry {
	const char *name;
	size_t      len;
	enum mpp_pixel_format fmt;
} fmt_map[] = {
	FMT_ENTRY("NV12",     MPP_FMT_NV12),
	FMT_ENTRY("NV21",     MPP_FMT_NV21),
	FMT_ENTRY("YUV420P",  MPP_FMT_YUV420P),
	FMT_ENTRY("YUV422P",  MPP_FMT_YUV422P),
	FMT_ENTRY("YUV444P",  MPP_FMT_YUV444P),
	FMT_ENTRY("YUV400",   MPP_FMT_YUV400),
	FMT_ENTRY("ARGB8888", MPP_FMT_ARGB_8888),
	FMT_ENTRY("ABGR8888", MPP_FMT_ABGR_8888),
	FMT_ENTRY("RGBA8888", MPP_FMT_RGBA_8888),
	FMT_ENTRY("BGRA8888", MPP_FMT_BGRA_8888),
	FMT_ENTRY("RGB888",   MPP_FMT_RGB_888),
	FMT_ENTRY("BGR888",   MPP_FMT_BGR_888),
	FMT_ENTRY("RGB565",   MPP_FMT_RGB_565),
	FMT_ENTRY("BGR565",   MPP_FMT_BGR_565),
};
#define FMT_MAP_N (sizeof(fmt_map) / sizeof(fmt_map[0]))

static const char *pix_fmt_name(enum mpp_pixel_format fmt)
{
	for (size_t i = 0; i < FMT_MAP_N; i++) {
		if (fmt == fmt_map[i].fmt)
			return fmt_map[i].name;
	}
	return "UNKNOWN";
}

static void print_help(char* program)
{
	printf("Compile time: %s %s\n", __DATE__, __TIME__);
	printf("Usage: %s [options]\n", program);
	printf("\t -i, --input: \t\t input stream file name\n");
	printf("\t -t, --dir: \t\t input directory, decode all pictures in it\n");
	printf("\t -f, --format: \t\t output pixel format\n");
	printf("\t -r, --rotate: \t\t enable clockwise rotate(0/90/180/270)\n");
	printf("\t -s, --scale: \t\t enable scale(1- 1/2 scale; 2- 1/4 scale; 3- 1/8 scale)\n");
	printf("\t -l, --flip: \t\t enable flip(1-horizontal flip; 2-vertical flip; 3-ver & hor flip)\n");
	printf("\t -o, --output: \t\t output decoded yuv file\n");
	printf("\t -c, --compare: \t\t compare with reference frame\n");
	printf("\t -y, --refdir: \t\t reference directory (default: alongside input)\n");
	printf("\t -e, --tolerance: \t\t max abs diff treated as equal (default 1)\n");
	printf("\t -h, --help: \t\t print help info\n");
	printf("Reference: <base>.yuv for planar YUV, <base>.rgb/.rgba for packed RGB "
	       "(same as -f).\n");
	printf("Example: %s -t /mnt/sdcard/PIC-JPEG -c -y /mnt/sdcard/rotation_90 -r 90\n",
	       program);
}

static int get_file_size(FILE* fp)
{
	long len;

	if (fseek(fp, 0, SEEK_END) != 0)
		return -1;
	len = ftell(fp);
	if (len < 0)
		return -1;
	fseek(fp, 0, SEEK_SET);
	return (int)len;
}

static int get_format_planes(enum mpp_pixel_format format)
{
	switch (format) {
		case MPP_FMT_ARGB_8888:
		case MPP_FMT_ABGR_8888:
		case MPP_FMT_RGBA_8888:
		case MPP_FMT_BGRA_8888:
		case MPP_FMT_RGB_888:
		case MPP_FMT_BGR_888:
		case MPP_FMT_RGB_565:
		case MPP_FMT_BGR_565:
		case MPP_FMT_YUV400:
			return 1;
		case MPP_FMT_NV12:
		case MPP_FMT_NV21:
			return 2;
		case MPP_FMT_YUV420P:
		case MPP_FMT_YUV444P:
		case MPP_FMT_YUV422P:
			return 3;
		default:
			loge("no support picture format %d, default argb8888", format);
			return 1;
	}
}

static int render_frame(struct mpp_frame *frame)
{
	struct aic_video_render *render = NULL;
	aic_video_render_create(&render);
	aic_video_render_init(render, AICFB_LAYER_TYPE_VIDEO, 0);
	aic_video_render_rend(render, frame);
	usleep(2000000);
	aic_video_render_destroy(render);

	return 0;
}

static int parse_rotation(char *str)
{
	if (STREQ(str, "90"))  return MPP_ROTATION_90;
	if (STREQ(str, "180")) return MPP_ROTATION_180;
	if (STREQ(str, "270")) return MPP_ROTATION_270;
	return MPP_ROTATION_0;
}

static int parse_flip(char *str)
{
	if (STREQ(str, "1")) return MPP_FLIP_H;
	if (STREQ(str, "2")) return MPP_FLIP_V;
	if (STREQ(str, "3")) return MPP_FLIP_H | MPP_FLIP_V;
	return 0;
}

static enum mpp_pixel_format parse_out_fmt(const char *str)
{
	for (size_t i = 0; i < FMT_MAP_N; i++) {
		if (strncasecmp(str, fmt_map[i].name, fmt_map[i].len) == 0)
			return fmt_map[i].fmt;
	}
	return -1;
}

static int detect_file_type(const char *ext)
{
	if (STREQ(ext, ".jpg") || STREQ(ext, ".jpeg"))
		return MPP_CODEC_VIDEO_DECODER_MJPEG;
	if (STREQ(ext, ".png"))
		return MPP_CODEC_VIDEO_DECODER_PNG;
	if (STREQ(ext, ".aicp"))
		return MPP_CODEC_VIDEO_DECODER_AICP;
	return -1;
}

static int save_yuv_to_file(struct mpp_frame *frame, const char *filename)
{
	int width = frame->buf.size.width;
	int height = frame->buf.size.height;
	int planes = get_format_planes(frame->buf.format);
	FILE *ofp;
	int i;

	ofp = fopen(filename, "wb");
	if (!ofp) {
		loge("open output file %s failed: %s", filename, strerror(errno));
		return -1;
	}

	/* Calculate bytes per pixel for packed single-plane formats */
	int bpp = 1;
	if (planes == 1) {
		switch (frame->buf.format) {
		case MPP_FMT_ARGB_8888:
		case MPP_FMT_ABGR_8888:
		case MPP_FMT_RGBA_8888:
		case MPP_FMT_BGRA_8888:
			bpp = 4; break;
		case MPP_FMT_RGB_888:
		case MPP_FMT_BGR_888:
			bpp = 3; break;
		case MPP_FMT_RGB_565:
		case MPP_FMT_BGR_565:
			bpp = 2; break;
		default:
			bpp = 1; break;
		}
	}

	/* packed formats: buf.size.width is the byte stride, use crop pixels */
	int packed = (planes == 1 && bpp > 1);
	int vis_w = frame->buf.crop_en ? frame->buf.crop.width : width;
	int vis_h = frame->buf.crop_en ? frame->buf.crop.height : height;

	for (i = 0; i < planes; i++) {
		int pw, ph;
		int stride = frame->buf.stride[i];
		unsigned char *buf;
		int row;

		/* Calculate plane dimensions */
		if (i == 0) {
			pw = packed ? vis_w * bpp : width * bpp;
			ph = packed ? vis_h : height;
		} else {
			switch (frame->buf.format) {
			case MPP_FMT_YUV420P:
				pw = width / 2;
				ph = height / 2;
				break;
			case MPP_FMT_YUV422P:
				pw = width / 2;
				ph = height;
				break;
			case MPP_FMT_YUV444P:
				pw = width;
				ph = height;
				break;
			case MPP_FMT_NV12:
			case MPP_FMT_NV21:
				/* interleaved UV plane: full width, half height */
				pw = width;
				ph = height / 2;
				break;
			default:
				pw = width;
				ph = height;
				break;
			}
		}

		buf = mmap(NULL, stride * ph, PROT_READ, MAP_SHARED,
			   frame->buf.fd[i], 0);
		if (buf == MAP_FAILED) {
			loge("mmap plane %d failed: %s", i, strerror(errno));
			fclose(ofp);
			return -1;
		}

		if (stride == pw) {
			fwrite(buf, 1, pw * ph, ofp);
		} else {
			for (row = 0; row < ph; row++)
				fwrite(buf + row * stride, 1, pw, ofp);
		}

		munmap(buf, stride * ph);
	}

	fclose(ofp);
	logi("save decoded yuv to %s (%dx%d, fmt=%d, planes=%d)",
	     filename, width, height, frame->buf.format, planes);
	return 0;
}

/* --------------- reference comparison (-c / -y / -e) --------------- */

#define REF_PATH_LEN	(512)

/* Reference base path: input path (or -y dir) with the extension removed. */
static void ref_base_path(const char *path, const char *ref_dir,
			  char *out, size_t out_size)
{
	const char *base = strrchr(path, '/');
	char *dot;
	size_t dlen;

	base = base ? base + 1 : path;
	if (ref_dir && ref_dir[0]) {
		dlen = strlen(ref_dir);
		snprintf(out, out_size, "%s%s%s", ref_dir,
			 ref_dir[dlen - 1] == '/' ? "" : "/", base);
	} else {
		snprintf(out, out_size, "%s", path);
	}

	dot = strrchr(out, '.');
	if (dot && !strchr(dot, '/'))
		*dot = '\0';
}

/* Bytes per pixel of packed formats, 0 for planar YUV. */
static int packed_bpp(enum mpp_pixel_format fmt)
{
	switch (fmt) {
	case MPP_FMT_ARGB_8888:
	case MPP_FMT_ABGR_8888:
	case MPP_FMT_RGBA_8888:
	case MPP_FMT_BGRA_8888:
		return 4;
	case MPP_FMT_RGB_888:
	case MPP_FMT_BGR_888:
		return 3;
	case MPP_FMT_RGB_565:
	case MPP_FMT_BGR_565:
		return 2;
	default:
		return 0;
	}
}

/* Allocated size of each decoded plane, for mmap(); returns plane count. */
static int plane_bytes(enum mpp_pixel_format fmt, int stride, int height,
		       int size[3])
{
	size[0] = stride * height;
	switch (fmt) {
	case MPP_FMT_YUV420P:
		size[1] = size[2] = size[0] / 4;
		return 3;
	case MPP_FMT_NV12:
	case MPP_FMT_NV21:
		size[1] = size[0] / 2;
		return 2;
	default:
		return 1;
	}
}

/*
 * Compare one plane against tightly packed reference rows.  ref_w is the
 * reference row width; it exceeds w for chroma of an odd-width picture.
 * Returns 0 on match, 1 on mismatch, -1 on error.
 */
static int cmp_rows(FILE *fp, const char *pic, const char *name,
		    const unsigned char *dec, int stride, int x, int y,
		    int ref_w, int w, int rows, int bpp, int tol)
{
	unsigned char *row;
	int i, b;

	if (w <= 0 || rows <= 0)
		return 0;

	row = malloc((size_t)ref_w * bpp);
	if (!row)
		return -1;

	for (i = 0; i < rows; i++) {
		const unsigned char *d;

		if (fread(row, 1, (size_t)ref_w * bpp, fp) !=
		    (size_t)ref_w * bpp) {
			loge("compare: %s: %s reference ended early", pic, name);
			free(row);
			return -1;
		}

		d = dec + (size_t)y * stride + (size_t)x * bpp;
		for (b = 0; b < w * bpp; b++) {
			int diff = row[b] - d[b];

			if (abs(diff) <= tol)
				continue;
			printf("[compare] %s: %s pixel(%d,%d) byte %d "
			       "ref=%d dec=%d diff=%d\n", pic, name,
			       x + b / bpp, y, b % bpp, row[b], d[b],
			       diff < 0 ? -diff : diff);
			free(row);
			return 1;
		}
		y++;
	}

	free(row);
	return 0;
}

/*
 * Compare a decoded frame with its reference (visible crop area, tightly
 * packed, same pixel format).  Returns 0 on match, 1 on mismatch, -1 on
 * error.
 */
static int cmp_with_ref(struct mpp_frame *frame, const char *ref_base, int tol)
{
	struct mpp_buf *buf = &frame->buf;
	const char *pic = strrchr(ref_base, '/');
	const char *exts[2];
	char path[REF_PATH_LEN];
	int bpp = packed_bpp(buf->format);
	int x0 = buf->crop_en ? buf->crop.x : 0;
	int y0 = buf->crop_en ? buf->crop.y : 0;
	int w = buf->crop_en ? buf->crop.width : buf->size.width;
	int h = buf->crop_en ? buf->crop.height : buf->size.height;
	int sizes[3] = {0, 0, 0};
	int num, i, n = 0, rc = -1;
	unsigned char *p[3] = {0};
	FILE *fp;

	pic = pic ? pic + 1 : ref_base;

	if (bpp == 3)
		exts[n++] = ".rgb";
	else if (bpp == 4)
		exts[n++] = ".rgba";
	exts[n++] = ".yuv";

	for (i = 0; i < n; i++) {
		snprintf(path, sizeof(path), "%s%s", ref_base, exts[i]);
		fp = fopen(path, "rb");
		if (fp)
			break;
	}
	if (i == n) {
		loge("compare: %s: no reference %s%s", pic, ref_base, exts[0]);
		return -1;
	}
	pic = strrchr(path, '/');
	pic = pic ? pic + 1 : path;

	num = plane_bytes(buf->format, buf->stride[0], buf->size.height, sizes);
	for (i = 0; i < num; i++) {
		p[i] = mmap(NULL, sizes[i], PROT_READ, MAP_SHARED, buf->fd[i], 0);
		if (p[i] == MAP_FAILED) {
			p[i] = NULL;
			goto out;
		}
	}

	if (buf->format == MPP_FMT_YUV420P) {
		int cw = (w + 1) / 2, ch = (h + 1) / 2;
		int vw = w / 2, vh = h / 2;
		int xc = (x0 + 1) / 2, yc = (y0 + 1) / 2;

		rc = cmp_rows(fp, pic, "Y", p[0], buf->stride[0], x0, y0,
			      w, w, h, 1, tol);
		if (!rc)
			rc = cmp_rows(fp, pic, "U", p[1], buf->stride[1], xc,
				      yc, cw, vw, vh, 1, tol);
		if (!rc && ch > vh &&
		    fseek(fp, (long)(ch - vh) * cw, SEEK_CUR))
			rc = -1;
		if (!rc)
			rc = cmp_rows(fp, pic, "V", p[2], buf->stride[2], xc,
				      yc, cw, vw, vh, 1, tol);
	} else if (bpp) {
		rc = cmp_rows(fp, pic, pix_fmt_name(buf->format), p[0],
			      buf->stride[0], x0, y0, w, w, h, bpp, tol);
	} else if (buf->format == MPP_FMT_NV12 ||
		   buf->format == MPP_FMT_NV21) {
		rc = cmp_rows(fp, pic, "Y", p[0], buf->stride[0], x0, y0,
			      w, w, h, 1, tol);
		if (!rc)
			rc = cmp_rows(fp, pic, "UV", p[1], buf->stride[1],
				      x0 & ~1, y0 / 2, w, w, h / 2, 1, tol);
	} else {
		loge("compare: %s: unsupported format %d", pic, buf->format);
	}

out:
	for (i = 0; i < num; i++)
		if (p[i])
			munmap(p[i], sizes[i]);
	fclose(fp);
	return rc;
}

/* Decode options, applied to every picture of a run (-i and -t alike) */
struct decode_opts {
	enum mpp_pixel_format out_fmt;
	int ver_scale;
	int hor_scale;
	int rot_flip_flag;
	const char *out_filename;	/* -o, single file mode only */
	int batch;			/* -t mode: no render, one line per picture */
	int cmp_en;			/* -c: compare with a reference frame */
	const char *ref_dir;		/* -y: reference directory */
	int cmp_tol;			/* -e: max abs diff treated as equal */
};

/* Geometry of one decoded picture */
struct frame_info {
	int width;
	int height;
	enum mpp_pixel_format format;
	int stride;
	int cmp_status;			/* 0: not compared, 1: match, -1: fail */
};

static const char *file_basename(const char *path)
{
	const char *slash = strrchr(path, '/');

	return slash ? slash + 1 : path;
}

static void report_frame(const char *tag, const char *path,
			 const struct frame_info *fi)
{
	printf("%s%-44s %5dx%-5d %-9s stride=%d", tag, file_basename(path),
	       fi->width, fi->height, pix_fmt_name(fi->format), fi->stride);
	if (fi->cmp_status > 0)
		printf(" compare OK");
	else if (fi->cmp_status < 0)
		printf(" compare FAIL");
	printf("\n");
}

static void print_frame_info(const char *filename, const struct frame_info *fi)
{
	printf("\n========================================\n");
	printf("Input file  : %s\n", filename ? filename : "?");
	printf("Resolution  : %dx%d\n", fi->width, fi->height);
	printf("Output fmt  : %s\n", pix_fmt_name(fi->format));
	printf("Stride      : %d\n", fi->stride);
	if (fi->cmp_status > 0)
		printf("Compare     : OK\n");
	else if (fi->cmp_status < 0)
		printf("Compare     : FAIL\n");
	printf("========================================\n\n");
}

/*
 * Detect the codec from the extension and open the picture.  On success the
 * caller owns *fp and must close it.
 */
static int open_picture(const char *path, FILE **fp, int *type, int *file_len)
{
	const char *ext = strrchr(path, '.');
	int len;

	if (!ext) {
		loge("unsupport this file: %s", path);
		return -1;
	}

	*type = detect_file_type(ext);
	if (*type < 0) {
		loge("unknown file type: %s", ext);
		return -1;
	}
	logd("decode type: 0x%02X", *type);

	*fp = fopen(path, "rb");
	if (!*fp) {
		loge("open %s failed: %s", path, strerror(errno));
		return -1;
	}

	len = get_file_size(*fp);
	if (len < 0) {
		loge("failed to get file size: %s", path);
		fclose(*fp);
		*fp = NULL;
		return -1;
	}
	*file_len = len;
	return 0;
}

/* Create the decoder for this picture and apply the output options. */
static int init_decoder(const char *path, int type, int file_len,
			const struct decode_opts *opts,
			struct mpp_decoder **dec)
{
	struct decode_config config = {
		.bitstream_buffer_size = (file_len + 1023 + 32) & (~1023),
		.extra_frame_num = 0,
		.packet_count = 1,
	};

	if (opts->out_fmt >= 0)
		config.pix_fmt = opts->out_fmt;
	else if (type == MPP_CODEC_VIDEO_DECODER_MJPEG)
		config.pix_fmt = MPP_FMT_YUV420P;
	else if (type == MPP_CODEC_VIDEO_DECODER_PNG)
		config.pix_fmt = MPP_FMT_ARGB_8888;

	*dec = mpp_decoder_create(type);
	if (!*dec) {
		loge("create decoder failed: %s", path);
		return -1;
	}

	if (opts->ver_scale || opts->hor_scale) {
		struct mpp_scale_ratio scale = {
			.hor_scale = opts->hor_scale,
			.ver_scale = opts->ver_scale
		};
		mpp_decoder_control(*dec, MPP_DEC_INIT_CMD_SET_SCALE, &scale);
	}
	if (opts->rot_flip_flag) {
		int flag = opts->rot_flip_flag;

		logw("rot_flip_flag: %d", flag);
		mpp_decoder_control(*dec, MPP_DEC_INIT_CMD_SET_ROT_FLIP_FLAG, &flag);
	}

	if (mpp_decoder_init(*dec, &config) < 0) {
		loge("decoder init failed: %s", path);
		mpp_decoder_destory(*dec);
		*dec = NULL;
		return -1;
	}
	return 0;
}

/* Feed the whole file as a single EOS packet. */
static int read_packet(struct mpp_decoder *dec, FILE *fp, int file_len,
		       const char *path)
{
	struct mpp_packet packet;
	int retry;
	int ret;

	memset(&packet, 0, sizeof(packet));
	for (retry = 0;
	     (ret = mpp_decoder_get_packet(dec, &packet, file_len)) > 0 &&
	     retry < DEC_RETRY_MAX; retry++)
		usleep(DEC_RETRY_DELAY_US);
	if (ret) {
		loge("get packet failed: %s, ret %d", path, ret);
		return -1;
	}

	if (fread(packet.data, 1, file_len, fp) != (size_t)file_len) {
		loge("fread failed: %s", path);
		return -1;
	}

	packet.size = file_len;
	packet.flag = PACKET_FLAG_EOS;
	mpp_decoder_put_packet(dec, &packet);
	return 0;
}

/* Decode the packet and fetch the resulting frame. */
static int decode_frame(struct mpp_decoder *dec, struct mpp_frame *frame,
			const char *path)
{
	int retry;
	int ret;

	for (retry = 0; (ret = mpp_decoder_decode(dec)) > 0 &&
	     retry < DEC_RETRY_MAX; retry++)
		usleep(DEC_RETRY_DELAY_US);
	if (ret) {
		/* a positive answer left after the retries is a failure too - the
		 * frame below would be a zeroed one and be reported as a pass */
		loge("decode error: %s, ret %d", path, ret);
		return -1;
	}

	memset(frame, 0, sizeof(*frame));
	for (retry = 0;
	     (ret = mpp_decoder_get_frame(dec, frame)) > 0 &&
	     retry < DEC_RETRY_MAX; retry++)
		usleep(DEC_RETRY_DELAY_US);
	if (ret) {
		loge("get frame failed: %s, ret %d", path, ret);
		return -1;
	}
	return 0;
}

static void fill_frame_info(const struct mpp_frame *frame,
			    struct frame_info *info)
{
	info->width = frame->buf.crop_en ? frame->buf.crop.width
					 : frame->buf.size.width;
	info->height = frame->buf.crop_en ? frame->buf.crop.height
					  : frame->buf.size.height;
	info->format = frame->buf.format;
	info->stride = frame->buf.stride[0];
	info->cmp_status = 0;
}

/*
 * Save, compare and render the frame as requested, then return it to the
 * decoder.  Returns 0 on success, -1 when the reference comparison failed.
 */
static int output_frame(struct mpp_decoder *dec, struct mpp_frame *frame,
			const char *path, const struct decode_opts *opts,
			struct frame_info *info)
{
	if (opts->out_filename)
		save_yuv_to_file(frame, opts->out_filename);

	if (opts->cmp_en) {
		char ref_base[REF_PATH_LEN];
		int cmp_ret;

		ref_base_path(path, opts->ref_dir, ref_base, sizeof(ref_base));
		logi("reference base: %s", ref_base);
		cmp_ret = cmp_with_ref(frame, ref_base, opts->cmp_tol);
		if (info)
			info->cmp_status = cmp_ret == 0 ? 1 : -1;
		if (cmp_ret != 0) {
			mpp_decoder_put_frame(dec, frame);
			return -1;
		}
	}

	if (!opts->batch)
		render_frame(frame);

	mpp_decoder_put_frame(dec, frame);
	return 0;
}

/*
 * Decode one picture.  Each call gets a decoder of its own - the frame manager
 * is built once from the first header it sees, so an instance cannot carry
 * over to a picture of another size or codec.  Returns 0 and fills info (when
 * not NULL) with the decoded geometry.
 */
static int decode_one_file(const char *path, const struct decode_opts *opts,
			   struct frame_info *info)
{
	struct mpp_decoder *dec = NULL;
	struct mpp_frame frame;
	FILE *fp = NULL;
	int file_len = 0;
	int type = 0;
	int ret = -1;

	if (open_picture(path, &fp, &type, &file_len))
		return -1;

	if (init_decoder(path, type, file_len, opts, &dec))
		goto out;

	if (read_packet(dec, fp, file_len, path))
		goto out;

	if (decode_frame(dec, &frame, path))
		goto out;

	if (info)
		fill_frame_info(&frame, info);

	ret = output_frame(dec, &frame, path, opts, info);

out:
	if (dec)
		mpp_decoder_destory(dec);
	if (fp)
		fclose(fp);
	return ret;
}

#define MAX_TEST_FILE	(256)
#define MAX_PATH_LEN	(1024)

/* 256KB of paths, too large for the stack */
static char g_file_list[MAX_TEST_FILE][MAX_PATH_LEN];

static int is_picture_file(const char *name)
{
	const char *ext = strrchr(name, '.');

	return ext && detect_file_type(ext) >= 0;
}

static int cmp_path(const void *a, const void *b)
{
	return strncmp((const char *)a, (const char *)b, MAX_PATH_LEN);
}

/*
 * Collect the pictures under dir, sorted by name so repeated runs report in
 * the same order.  Returns the count, or -1 on error.
 */
static int collect_files(const char *dir)
{
	struct dirent *ent;
	DIR *d;
	size_t dlen;
	int n = 0;

	d = opendir(dir);
	if (!d) {
		loge("opendir %s failed: %s", dir, strerror(errno));
		return -1;
	}

	dlen = strlen(dir);
	while ((ent = readdir(d)) != NULL) {
		if (ent->d_name[0] == '.')
			continue;
		if (!is_picture_file(ent->d_name))
			continue;
		if (n >= MAX_TEST_FILE) {
			logw("too many files under %s, only the first %d are tested",
			     dir, MAX_TEST_FILE);
			break;
		}

		snprintf(g_file_list[n], MAX_PATH_LEN, "%s%s%s", dir,
			 (dlen && dir[dlen - 1] == '/') ? "" : "/", ent->d_name);
		n++;
	}
	closedir(d);

	qsort(g_file_list, n, MAX_PATH_LEN, cmp_path);
	return n;
}

/*
 * Decode every picture under dir, one line each.  Returns 0 when they all
 * decoded, -1 otherwise, so a single failure reaches the caller's exit status.
 */
static int decode_dir(const char *dir, const struct decode_opts *opts)
{
	struct frame_info fi;
	char tag[32];
	int total, ok = 0, fail = 0;
	int cmp_checked = 0, cmp_bad = 0;
	int i, ret;

	total = collect_files(dir);
	if (total < 0)
		return -1;
	if (total == 0) {
		loge("no supported picture (.jpg/.jpeg/.png/.aicp) under %s", dir);
		return -1;
	}

	printf("decode %d picture(s) under %s\n", total, dir);
	for (i = 0; i < total; i++) {
		snprintf(tag, sizeof(tag), "[%3d/%3d] ", i + 1, total);

		/* the reason itself is already logged by decode_one_file() */
		memset(&fi, 0, sizeof(fi));
		ret = decode_one_file(g_file_list[i], opts, &fi);
		if (ret < 0) {
			fail++;
			printf("%s%-44s FAIL%s\n", tag,
			       file_basename(g_file_list[i]),
			       fi.cmp_status < 0 ? " (compare)" : "");
		} else {
			ok++;
			report_frame(tag, g_file_list[i], &fi);
		}
		if (fi.cmp_status) {
			cmp_checked++;
			if (fi.cmp_status < 0)
				cmp_bad++;
		}
	}

	printf("----------------------------------------\n");
	printf("total %d, ok %d, fail %d\n", total, ok, fail);
	if (cmp_checked)
		printf("compare: %d picture(s), %d bad\n", cmp_checked, cmp_bad);
	printf("----------------------------------------\n");

	return fail ? -1 : 0;
}

int main(int argc, char **argv)
{
	int ret = 0;
	int opt;
	struct frame_info fi;
	struct decode_opts opts = {
		.out_fmt = -1,
		.out_filename = NULL,
		.batch = 0,
		.cmp_en = 0,
		.ref_dir = NULL,
		.cmp_tol = 1,
	};
	const char *input_file = NULL;
	const char *input_dir = NULL;

	while ((opt = getopt(argc, argv, "i:t:f:s:r:l:o:ce:y:h")) != -1) {
		switch (opt) {
		case 'i':
			logd("file path: %s", optarg);
			input_file = optarg;
			break;
		case 't':
			logd("dir path: %s", optarg);
			input_dir = optarg;
			break;
		case 'f':
			opts.out_fmt = parse_out_fmt(optarg);
			if ((int)opts.out_fmt < 0) {
				loge("unsupport format: %s", optarg);
				print_help(argv[0]);
				ret = -1;
				goto out;
			}
			logi("output pixel format: %s (%d)",
			     pix_fmt_name(opts.out_fmt), opts.out_fmt);
			break;
		case 's':
			opts.ver_scale = atoi(optarg);
			opts.hor_scale = opts.ver_scale = opts.ver_scale > 3 ? 3 : opts.ver_scale;
			logd("scale: %d", opts.ver_scale);
			break;
		case 'r': opts.rot_flip_flag |= parse_rotation(optarg); break;
		case 'l': opts.rot_flip_flag |= parse_flip(optarg);     break;
		case 'o': opts.out_filename = optarg;                   break;
		case 'c':
			opts.cmp_en = 1;
			logi("compare with reference frame enabled");
			break;
		case 'y':
			opts.ref_dir = optarg;
			logi("reference dir: %s", opts.ref_dir);
			break;
		case 'e':
			opts.cmp_tol = atoi(optarg);
			if (opts.cmp_tol < 0)
				opts.cmp_tol = 0;
			logi("compare tolerance: %d", opts.cmp_tol);
			break;
		case 'h':
		default:
			print_help(argv[0]);
			ret = -1;
			goto out;
		}
	}

	if (input_file && input_dir) {
		loge("-i and -t are mutually exclusive");
		ret = -1;
		goto out;
	}

	if (input_dir) {
		opts.batch = 1;
		/* A sweep does not render: render_frame() holds each picture for
		 * 2s, which would dominate the run.  Use -i to look at one. */
		if (opts.out_filename) {
			logw("-o is ignored in batch mode");
			opts.out_filename = NULL;
		}
		ret = decode_dir(input_dir, &opts);
		goto out;
	}

	if (!input_file) {
		loge("please input the right file path");
		print_help(argv[0]);
		ret = -1;
		goto out;
	}

	ret = decode_one_file(input_file, &opts, &fi);
	if (ret == 0)
		print_frame_info(input_file, &fi);

out:
	return ret;
}
