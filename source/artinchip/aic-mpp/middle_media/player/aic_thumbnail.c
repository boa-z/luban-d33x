/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: thumbnail extractor — decode NV12 → VP scale → dmabuf frame
 *
 * MJPEG: decoder supports 1/2, 1/4, 1/8 built-in downscale.
 *        VP hardware second-scale -> dmabuf frame.
 * H264 etc.: decode full-size → VP hardware scale.
 */

#include "aic_thumbnail.h"
#include "aic_parser.h"
#include "aic_video_process.h"
#include "dma_allocator.h"
#include "mpp_decoder.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PACKET_COUNT     (64)
#define MAX_PACKET_SIZE      (1024 * 1024)
#define MAX_EXTRA_DATA_SIZE  (4 * 1024)

struct aic_thumbnail {
	struct aic_parser *parser;
	struct aic_av_media_info media_info;
	int prepared;

	struct mpp_decoder *decoder;
	struct decode_config dec_cfg;
	int decoder_inited;
	int dec_fmt;

	struct aic_video_process *vp;

	/* GE-allocated thumbnail output */
	int dma_fd;
	struct mpp_frame *thumb_frame;

	/* codec type (cached for path selection) */
	int is_mjpeg;

	/* MJPEG built-in scale (0=none, 1=1/2, 2=1/4, 3=1/8) */
	int mjpeg_scale;

	/* MJPEG path: thumb_frame points here (decoder-owned buffer) */
	struct mpp_frame dec_frame;

	/* JPEG image file support (standalone .jpg/.jpeg, no container) */
	int is_picture;
	char *file_path;
};

/*
 * Check if URL has a .jpg or .jpeg extension (case-insensitive).
 */
static int is_jpeg_extension(const char *url)
{
	const char *dot = strrchr(url, '.');
	if (!dot)
		return 0;

	if (strncmp(dot + 1, "jpg", 3) == 0 ||
	    strncmp(dot + 1, "jpeg", 4) == 0 ||
	    strncmp(dot + 1, "JPG", 3) == 0 ||
	    strncmp(dot + 1, "JPEG", 4) == 0)
		return 1;

	return 0;
}

/*
 * MJPEG: pick best built-in downscale (1/2, 1/4, 1/8).
 * Returns scale value (1, 2, 3) or 0 for 1/1 (no scale).
 */
static int pick_mjpeg_scale(int src_w, int src_h, int max_w, int max_h)
{
	int s;

	for (s = 3; s >= 1; s--) { /* try smallest first (1/8 -> 1/2) */
		int div = 1 << s;  /* 2, 4, 8 */
		if (src_w / div >= max_w || src_h / div >= max_h)
			return s;
	}
	return 0; /* 1/1 -- already smaller than target */
}

static void destroy_decoder(struct aic_thumbnail *t)
{
	if (t->decoder) {
		mpp_decoder_destory(t->decoder);
		t->decoder = NULL;
		t->decoder_inited = 0;
	}
}

static int malloc_thumb_frame(struct mpp_frame *thumb_frame, int dma_fd,
			       int width, int height, enum mpp_pixel_format fmt)
{
	unsigned int stride[3], phy[3];
	int ret = 0;

	if (!thumb_frame)
		return -1;

	ret = dmabuf_alloc_planar(dma_fd, width, height, fmt, stride,
				  thumb_frame->buf.fd, phy);
	if (ret) {
		loge("dmabuf_alloc_planar failed");
		return -1;
	}

	thumb_frame->buf.buf_type = MPP_DMA_BUF_FD;
	thumb_frame->buf.format = fmt;
	thumb_frame->buf.stride[0] = stride[0];
	thumb_frame->buf.stride[1] = stride[1];
	thumb_frame->buf.size.width = width;
	thumb_frame->buf.size.height = height;

	return 0;
}


static void free_thumb_frame(struct mpp_frame *thumb_frame)
{
	if (!thumb_frame)
		return;

	if (thumb_frame->buf.fd[0] > 0) {
		dmabuf_free(thumb_frame->buf.fd[0]);
		thumb_frame->buf.fd[0] = 0;
	}
	if (thumb_frame->buf.fd[1] > 0) {
		dmabuf_free(thumb_frame->buf.fd[1]);
		thumb_frame->buf.fd[1] = 0;
	}
	logd("free_thumb_frame");
}

static void release_thumb_frame(struct aic_thumbnail *t)
{
	if (!t->thumb_frame)
		return;

	free_thumb_frame(t->thumb_frame);
	mpp_free(t->thumb_frame);
	if (t->dma_fd >= 0) {
		dmabuf_device_close(t->dma_fd);
		t->dma_fd = -1;
	}
	logd("release_thumb_frame");

	t->thumb_frame = NULL;
}

static int set_video_url(struct aic_thumbnail *t, const char *url)
{
	int ret;

	if (t->parser) {
		aic_parser_destroy(t->parser);
		t->parser = NULL;
		t->prepared = 0;
	}

	ret = aic_parser_create((unsigned char *)url, &t->parser);
	if (ret || !t->parser) {
		loge("aic_parser_create failed for %s", url);
		return -1;
	}

	ret = aic_parser_init(t->parser);
	if (ret) {
		loge("aic_parser_init failed");
		aic_parser_destroy(t->parser);
		t->parser = NULL;
		return -1;
	}

	memset(&t->media_info, 0, sizeof(t->media_info));
	ret = aic_parser_get_media_info(t->parser, &t->media_info);
	if (ret)
		logw("aic_parser_get_media_info returned %d", ret);

	t->prepared = 1;
	return 0;
}

static int set_picture_url(struct aic_thumbnail *t, const char *url)
{
	/* Reset JPEG state */
	if (t->file_path) {
		mpp_free(t->file_path);
		t->file_path = NULL;
	}

	t->file_path = (char *)mpp_alloc(strlen(url) + 1);
	if (!t->file_path) {
		loge("mpp_alloc file_path failed");
		return -1;
	}
	memcpy(t->file_path, url, strlen(url) + 1);

	t->is_picture = 1;
	t->prepared = 1;

	memset(&t->media_info, 0, sizeof(t->media_info));
	t->media_info.has_video = 1;
	t->media_info.has_audio = 0;
	t->media_info.seek_able = 0;
	t->media_info.video_stream.codec_type =
		MPP_CODEC_VIDEO_DECODER_MJPEG;
	/* width/height unknown until decode — set to 0 so
		* pick_mjpeg_scale() returns 0 (full-res decode).
		*/

	logd("JPEG image mode: %s", url);

	return 0;
}

struct aic_thumbnail *aic_thumbnail_create(void)
{
	struct aic_thumbnail *t;

	t = (struct aic_thumbnail *)mpp_alloc(sizeof(struct aic_thumbnail));
	if (!t) {
		loge("mpp_alloc aic_thumbnail failed");
		return NULL;
	}
	memset(t, 0, sizeof(struct aic_thumbnail));
	t->dma_fd = -1;

	return t;
}

void aic_thumbnail_destroy(struct aic_thumbnail *t)
{
	if (!t)
		return;

	if (t->vp) {
		aic_vp_destroy(t->vp);
		t->vp = NULL;
	}

	destroy_decoder(t);
	release_thumb_frame(t);

	if (t->is_picture) {
		if (t->file_path) {
			mpp_free(t->file_path);
			t->file_path = NULL;
		}
	} else {
		if (t->parser) {
			aic_parser_destroy(t->parser);
			t->parser = NULL;
		}
	}

	mpp_free(t);
	logd("aic_thumbnail destroyed");
}

int aic_thumbnail_set_url(struct aic_thumbnail *t, const char *url)
{
	if (!t || !url)
		return -1;

	t->is_picture = 0;
	logd("opening: %s", url);

	/* JPEG image: skip parser, decode file directly */
	if (is_jpeg_extension(url)) {
		return set_picture_url(t, url);
	} else {
		return set_video_url(t, url);
	}
}

int aic_thumbnail_get_media_info(struct aic_thumbnail *t,
				 struct aic_av_media_info *info)
{
	if (!t || !info)
		return -1;
	if (!t->prepared) {
		loge("data source not set");
		return -1;
	}
	memcpy(info, &t->media_info, sizeof(*info));
	return 0;
}

static int init_decoder(struct aic_thumbnail *t, int dst_w, int dst_h,
			enum mpp_pixel_format fmt, int packet_size)
{
	struct decode_config *cfg = &t->dec_cfg;
	enum mpp_codec_type codec;
	int ret;

	if (t->decoder_inited && t->dec_fmt == fmt)
		return 0;

	destroy_decoder(t);

	if (!t->media_info.has_video) {
		loge("no video stream");
		return -1;
	}
	codec = t->media_info.video_stream.codec_type;

	t->decoder = mpp_decoder_create(codec);
	if (!t->decoder) {
		loge("mpp_decoder_create failed, codec=%d", codec);
		return -1;
	}

	t->is_mjpeg = (codec == MPP_CODEC_VIDEO_DECODER_MJPEG);
	memset(cfg, 0, sizeof(*cfg));
	cfg->pix_fmt = fmt;
	if (t->is_mjpeg) {
		cfg->bitstream_buffer_size = (packet_size + 1023) & ~1023;
		cfg->packet_count = 1;
	} else {
		// H.264: include the key frame data + extra data
		cfg->bitstream_buffer_size =
			(packet_size + MAX_EXTRA_DATA_SIZE + 1023) & ~1023;
		cfg->packet_count = 2;
	}
	cfg->extra_frame_num = 0;
	logd("decoder_codec:%d, bs_size:%d, packet_count:%d", codec,
	     cfg->bitstream_buffer_size, cfg->packet_count);

	ret = mpp_decoder_init(t->decoder, cfg);
	if (ret) {
		loge("mpp_decoder_init failed: %d", ret);
		goto err;
	}

	/* H.264: decode only one frame, minimal buffer */
	if (!t->is_mjpeg) {
		int one_frame = 1;
		mpp_decoder_control(t->decoder, MPP_DEC_SET_DECODE_ONE_FRAME,
				    &one_frame);
	}

	/* MJPEG: set built-in hardware downscale */
	t->mjpeg_scale = 0;
	if (t->is_mjpeg) {
		int src_w = t->media_info.video_stream.width;
		int src_h = t->media_info.video_stream.height;

		t->mjpeg_scale = pick_mjpeg_scale(src_w, src_h, dst_w, dst_h);
		if (t->mjpeg_scale > 0) {
			struct mpp_scale_ratio ratio;
			ratio.hor_scale = t->mjpeg_scale;
			ratio.ver_scale = t->mjpeg_scale;
			ret = mpp_decoder_control(
			    t->decoder, MPP_DEC_INIT_CMD_SET_SCALE, &ratio);
			if (ret)
				loge("MJPEG set scale %d failed",
				     t->mjpeg_scale);
			else
				logd("MJPEG downscale 1/%d",
				     1 << t->mjpeg_scale);
		}
	}

	t->decoder_inited = 1;
	t->dec_fmt = fmt;

	/* H.264: send codec private data (SPS/PPS) to decoder */
	if (t->media_info.video_stream.extra_data_size > 0 &&
		t->media_info.video_stream.extra_data) {
		struct mpp_packet epkt = {0};
		ret = mpp_decoder_get_packet(
			t->decoder, &epkt,
			t->media_info.video_stream.extra_data_size);
		if (ret == 0) {
			memcpy(epkt.data, t->media_info.video_stream.extra_data,
				t->media_info.video_stream.extra_data_size);
			epkt.size = t->media_info.video_stream.extra_data_size;
			epkt.flag = PACKET_FLAG_EXTRA_DATA;
			mpp_decoder_put_packet(t->decoder, &epkt);
			mpp_decoder_decode(t->decoder);
			logd("extra_data sent: %d bytes",
				t->media_info.video_stream.extra_data_size);
		}
	}
	logd("decoder initialized, codec=%d, %dx%d", codec,
		t->media_info.video_stream.width,
		t->media_info.video_stream.height);

	return 0;

err:
	destroy_decoder(t);
	return -1;
}

static int feed_and_decode(struct aic_thumbnail *t, struct aic_parser_packet *pkt, struct mpp_frame *out)
{
	struct mpp_packet mpkt = {0};
	int ret;

	if (!t || !t->decoder || !pkt || !out) {
		loge("invalid params");
		return -1;
	}

	ret = mpp_decoder_get_packet(t->decoder, &mpkt, pkt->size);
	if (ret < 0 || !mpkt.data) {
		loge("decoder get_packet failed (ret=%d, data=%p), skip", ret,
		     mpkt.data);
		return -1;
	}

	pkt->data = mpkt.data;
	ret = aic_parser_read(t->parser, pkt);
	if (ret < 0) {
		mpp_decoder_return_packet(t->decoder, &mpkt);
		return -1;
	}

	mpkt.size = pkt->size;
	mpkt.pts = pkt->pts;
	mpkt.flag = pkt->flag;

	ret = mpp_decoder_put_packet(t->decoder, &mpkt);
	if (ret < 0) {
		loge("decoder put_packet failed");
		return -1;
	}

	ret = mpp_decoder_decode(t->decoder);
	if (ret < 0) {
		loge("decode returned %d", ret);
		return -1;
	}

	memset(out, 0, sizeof(*out));
	ret = mpp_decoder_get_frame(t->decoder, out);
	if (ret != 0) {
		loge("decoder get_frame failed: %d", ret);
		return -1;
	}

	return 0;
}

/* ─── VP scale → heap mpp_frame ──────────────────────────────────── */

static int init_vp(struct aic_thumbnail *t)
{
	int ret;

	if (t->vp)
		return 0;

	ret = aic_vp_create(&t->vp);
	if (ret || !t->vp) {
		loge("aic_vp_create failed");
		return -1;
	}
	ret = aic_vp_init(t->vp);
	if (ret) {
		loge("aic_vp_init failed");
		aic_vp_destroy(t->vp);
		t->vp = NULL;
		return -1;
	}
	return 0;
}

static struct mpp_frame *scale_frame(struct aic_thumbnail *t,
				     struct mpp_frame *src, int dst_w,
				     int dst_h, enum mpp_pixel_format fmt)
{
	struct mpp_frame *dst = NULL;
	int ret;

	ret = init_vp(t);
	if (ret)
		return NULL;

	release_thumb_frame(t);

	dst = (struct mpp_frame *)mpp_alloc(sizeof(struct mpp_frame));
	if (!dst) {
		loge("mpp_alloc mpp_frame failed");
		aic_vp_destroy(t->vp);
		t->vp = NULL;
		return NULL;
	}
	memset(dst, 0, sizeof(struct mpp_frame));

	t->dma_fd = dmabuf_device_open();
	if (t->dma_fd < 0) {
		loge("dmabuf_device_open failed");
		goto fail;
	}
	ret = malloc_thumb_frame(dst, t->dma_fd, dst_w, dst_h, fmt);
	if (ret < 0) {
		loge("malloc_thumb_frame failed %d.", ret);
		goto fail;
	}

	/* GE wrote to dmabuf via DMA — invalidate CPU cache for coherency */
	dmabuf_sync(dst->buf.fd[0], CACHE_INVALID);
	if (dst->buf.fd[1] > 0)
		dmabuf_sync(dst->buf.fd[1], CACHE_INVALID);

	ret = aic_vp_process(t->vp, src, dst, MPP_ROTATION_0);
	if (ret) {
		loge("aic_vp_process (scale) failed: %d", ret);
		free_thumb_frame(dst);
		goto fail;
	}

	aic_vp_destroy(t->vp);
	t->vp = NULL;

	t->thumb_frame = dst;
	logd("VP scaled: %dx%d, fd=%d", dst_w, dst_h, dst->buf.fd[0]);
	return dst;

fail:
	if (t->vp) {
		aic_vp_destroy(t->vp);
		t->vp = NULL;
	}
	if (dst) {
		mpp_free(dst);
	}
	if (t->dma_fd > 0) {
		dmabuf_device_close(t->dma_fd);
		t->dma_fd = -1;
	}
	return NULL;
}

/* ─── JPEG image thumbnail path ──────────────────────────────────── */

static struct mpp_frame *get_pic_thumb_frame(struct aic_thumbnail *t,
					      struct aic_thumbnail_frame_info *info)
{
	struct mpp_frame *thumb = NULL;
	struct mpp_frame frame;
	struct mpp_packet mpkt = {0};
	int frame_got = 0;
	int dst_w, dst_h;
	long file_size;
	FILE *fp;
	int ret;

	dst_w = (int)(info->width & ~1);
	dst_h = (int)(info->height & ~1);

	/* 1. get file size */
	fp = fopen(t->file_path, "rb");
	if (!fp) {
		loge("failed to open %s", t->file_path);
		return NULL;
	}
	fseek(fp, 0, SEEK_END);
	file_size = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	if (file_size <= 0 || file_size > MAX_PACKET_SIZE) {
		loge("invalid JPEG file size: %ld", file_size);
		fclose(fp);
		return NULL;
	}

	/* 2. init MJPEG decoder (full-res: width/height=0 disables built-in downscale) */
	ret = init_decoder(t, dst_w, dst_h, MPP_FMT_NV12, (int)file_size);
	if (ret) {
		loge("init_decoder failed for JPEG");
		fclose(fp);
		return NULL;
	}

	/* 3. get decoder packet buffer and read entire file */
	ret = mpp_decoder_get_packet(t->decoder, &mpkt, (int)file_size);
	if (ret < 0 || !mpkt.data) {
		loge("decoder get_packet failed (ret=%d)", ret);
		fclose(fp);
		goto fail;
	}

	ret = (int)fread(mpkt.data, 1, (size_t)file_size, fp);
	fclose(fp);

	if (ret != file_size) {
		loge("failed to read JPEG file: %d/%ld", ret, file_size);
		mpp_decoder_return_packet(t->decoder, &mpkt);
		goto fail;
	}

	mpkt.size = (int)file_size;
	mpkt.pts = 0;
	mpkt.flag = PACKET_FLAG_KEY;

	/* 4. decode */
	ret = mpp_decoder_put_packet(t->decoder, &mpkt);
	if (ret < 0) {
		loge("decoder put_packet failed: %d", ret);
		goto fail;
	}

	ret = mpp_decoder_decode(t->decoder);
	if (ret < 0) {
		loge("decode JPEG failed: %d", ret);
		goto fail;
	}

	memset(&frame, 0, sizeof(frame));
	ret = mpp_decoder_get_frame(t->decoder, &frame);
	if (ret != 0) {
		loge("decoder get_frame failed: %d", ret);
		goto fail;
	}
	frame_got = 1;

	logd("JPEG decoded: %dx%d", frame.buf.size.width, frame.buf.size.height);

	/* 5. scale to target size */
	thumb = scale_frame(t, &frame, dst_w, dst_h, info->format);
	if (!thumb)
		loge("scale_frame failed for JPEG");

fail:
	if (frame_got)
		mpp_decoder_put_frame(t->decoder, &frame);
	destroy_decoder(t);
	return thumb;
}

static struct mpp_frame *get_video_thumb_frame(struct aic_thumbnail *t,
					      struct aic_thumbnail_frame_info *info)
{
	int packet_size = MAX_PACKET_SIZE;
	struct mpp_frame *thumb = NULL;
	struct aic_parser_packet ppkt;
	struct mpp_frame frame = {0};
	int frame_got = 0;
	int dst_w, dst_h;
	int64_t time_us;
	int n_packets;
	int ret;

	time_us = info->time_us;	

	/* 1. seek */
	if (time_us < 0) {
		time_us = t->media_info.duration / 2;
	}

	if (t->media_info.seek_able && time_us > 0) {
		ret = aic_parser_seek(t->parser, time_us);
		if (ret) {
			logw("seek to %lld us failed, try seek to 0",
			     (long long)time_us);
			aic_parser_seek(t->parser, 0);
		}
	}
	dst_w = (int)(info->width & ~1);
	dst_h = (int)(info->height & ~1);

	/* 2. peek the video packet to size the bitstream buffer */
	memset(&ppkt, 0, sizeof(ppkt));
	for (n_packets = 0; n_packets < MAX_PACKET_COUNT; n_packets++) {
		ret = aic_parser_peek(t->parser, &ppkt);
		if (ret == 0 && ppkt.size > 0 && ppkt.type == MPP_MEDIA_TYPE_VIDEO) {
			packet_size = ppkt.size;
			break;
		}
	}
	if (n_packets >= MAX_PACKET_COUNT) {
		loge("peek valid packet failed.");
		goto fail;
	}

	/* 3. init decoder */
	ret = init_decoder(t, dst_w, dst_h, MPP_FMT_NV12, packet_size);
	if (ret) {
		loge("init_decoder failed");
		goto fail;
	}

	/* 4. feed packets and decode a frame */
	memset(&frame, 0, sizeof(frame));
	ret = feed_and_decode(t, &ppkt, &frame);
	if (ret == 0) {
		frame_got = 1;
	} else if (ret < 0) {
		loge("feed error %d at packet %d", ret, n_packets);
		goto fail;
	}

	logd("decoded: %dx%d", frame.buf.size.width, frame.buf.size.height);

	/* 5. scale + format convert NV12 -> RGB/NV12 */
	thumb = scale_frame(t, &frame, dst_w, dst_h, info->format);
	if (!thumb) {
		loge("scale_frame failed");
	}

fail:
	if (t) {
		if (frame_got)
			mpp_decoder_put_frame(t->decoder, &frame);
		destroy_decoder(t);
	}
	return thumb;
}

struct mpp_frame *aic_thumbnail_get_frame(struct aic_thumbnail *t,
					  struct aic_thumbnail_frame_info *info)
{
	if (!t || !info)
		return NULL;


	if (!t->prepared) {
		loge("data source not set");
		return NULL;
	}
	if (!t->media_info.has_video) {
		loge("no video stream in media");
		return NULL;
	}

	if (info->width <= 0 || info->width > THUMB_MAX_WIDTH) {
		info->width = THUMB_MAX_WIDTH;
	}
	if (info->height <= 0 || info->height > THUMB_MAX_HEIGHT) {
		info->height = THUMB_MAX_HEIGHT;
	}

	/* JPEG image: skip parser seek/peek, decode raw file directly */
	if (t->is_picture)
		return get_pic_thumb_frame(t, info);
	else
		return get_video_thumb_frame(t, info);
}

int aic_thumbnail_put_frame(struct aic_thumbnail *t, struct mpp_frame *frame)
{
	if (!t || !frame)
		return -1;
	if (frame != t->thumb_frame) {
		loge("put_frame: frame mismatch");
		return -1;
	}
	release_thumb_frame(t);
	return 0;
}
