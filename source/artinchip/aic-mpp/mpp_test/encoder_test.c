/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <qi.xu@artinchip.com>
 * Desc: encoder test demo - encode YUV file to JPEG/H264
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <getopt.h>
#include <time.h>

#include "mpp_encoder.h"
#include "mpp_codec.h"
#include <math.h>
#include "mpp_log.h"
#include "mpp_comm.h"
#include "dma_allocator.h"
#include "mpp_frame_allocator.h"

#undef LOG_TAG
#define LOG_TAG "encoder_test"

struct test_config {
	char *input_file;
	char *output_file;
	int format;
	int width;
	int height;
	enum mpp_codec_type codec_type;
	int frame_count;
	int quality;
	/* rate control parameters */
	enum MPP_ENC_RC_MODE rc_mode;
	int target_bps;
	int max_bps;
	int min_bps;
	int qp_min;
	int qp_max;
	int qp_init;
	int frame_rate;
	int gop;
	enum MPP_ENC_PROFILE profile;
};

#define FMT_ENTRY(s, fmt) { s, sizeof(s), fmt }

static const struct fmt_entry {
	const char *name;
	size_t      len;
	enum mpp_pixel_format fmt;
} fmt_map[] = {
	FMT_ENTRY("NV12",     MPP_FMT_NV12),
	FMT_ENTRY("NV21",     MPP_FMT_NV21),
	FMT_ENTRY("YUV420P",  MPP_FMT_YUV420P),
};

static const char *pix_fmt_name(enum mpp_pixel_format fmt)
{
	for (size_t i = 0; i < MPP_ARRAY_ELEMS(fmt_map); i++) {
		if (fmt == fmt_map[i].fmt)
			return fmt_map[i].name;
	}
	return "UNKNOWN";
}

static enum mpp_pixel_format parse_fmt(const char *str)
{
	for (size_t i = 0; i < MPP_ARRAY_ELEMS(fmt_map); i++) {
		if (strncasecmp(str, fmt_map[i].name, fmt_map[i].len) == 0)
			return fmt_map[i].fmt;
	}
	return -1;
}

/* Long option ids (returned by getopt_long) */
enum encoder_opt_id {
	OPT_HELP = 0,
	OPT_RC_MODE,
	OPT_TARGET_BPS,
	OPT_MAX_BPS,
	OPT_MIN_BPS,
	OPT_QP_MIN,
	OPT_QP_MAX,
	OPT_QP_INIT,
	OPT_FPS,
	OPT_GOP,
	OPT_PROFILE_BP,
	OPT_PROFILE_MP,
	OPT_PROFILE_HP,
};

static const struct option long_options[] = {
	{"input",     required_argument, 0, 'i'},
	{"output",    required_argument, 0, 'o'},
	{"format",    required_argument, 0, 'f'},
	{"width",     required_argument, 0, 'w'},
	{"height",    required_argument, 0, 'h'},
	{"codec",     required_argument, 0, 'c'},
	{"frames",    required_argument, 0, 'n'},
	{"quality",   required_argument, 0, 'q'},
	{"rc-mode",   required_argument, 0, OPT_RC_MODE},
	{"target-bps", required_argument, 0, OPT_TARGET_BPS},
	{"max-bps",   required_argument, 0, OPT_MAX_BPS},
	{"min-bps",   required_argument, 0, OPT_MIN_BPS},
	{"qp-min",    required_argument, 0, OPT_QP_MIN},
	{"qp-max",    required_argument, 0, OPT_QP_MAX},
	{"qp-init",   required_argument, 0, OPT_QP_INIT},
	{"fps",       required_argument, 0, OPT_FPS},
	{"gop",       required_argument, 0, OPT_GOP},
	{"bp",        no_argument,      0, OPT_PROFILE_BP},
	{"mp",        no_argument,      0, OPT_PROFILE_MP},
	{"hp",        no_argument,      0, OPT_PROFILE_HP},
	{"help",      no_argument,      0, OPT_HELP},
	{0, 0, 0, 0}
};

static void print_usage(const char *prog)
{
	printf("Usage: %s [options]\n", prog);
	printf("Options:\n");
	printf("  -i, --input <file>      Input YUV file path (required)\n");
	printf("  -o, --output <file>     Output file path (required)\n");
	printf("  -f, --format <fmt>      Input pixel format: YUV420P, NV12, NV21\n");
	printf("  -w, --width <num>       Image width (required)\n");
	printf("  -h, --height <num>      Image height (required)\n");
	printf("  -c, --codec <type>      Codec type: jpeg or h264 (default: jpeg)\n");
	printf("  -n, --frames <num>      Number of frames to encode (default: 1)\n");
	printf("  -q, --quality <num>     JPEG quality 1-100 (default: 85)\n");
	printf("\nH264 Rate Control Options:\n");
	printf("  --rc-mode <mode>        Rate control mode: fixqp, cbr, vbr (default: fixqp)\n");
	printf("  --target-bps <bps>      Target bitrate in bps (default: 4000000)\n");
	printf("  --max-bps <bps>         Max bitrate in bps (VBR only)\n");
	printf("  --min-bps <bps>         Min bitrate in bps (VBR only)\n");
	printf("  --qp-min <0-51>         Min QP (default: 20)\n");
	printf("  --qp-max <0-51>         Max QP (default: 45)\n");
	printf("  --qp-init <0-51>        Initial QP (default: auto)\n");
	printf("  --fps <num>             Frame rate for bitrate stats (default: 30)\n");
	printf("  --gop <num>             I frame interval, GOP size (default: 30)\n");
	printf("  --bp                    H264 profile: baseline (default)\n");
	printf("  --mp                    H264 profile: main\n");
	printf("  --hp                    H264 profile: high (constrained high)\n");
	printf("  --help                  Show this help message\n");

	printf("\nExample:\n");
	printf("  %s -i input.yuv -o output.jpg -w 1920 -h 1080 -c jpeg\n", prog);
	printf("  %s -i input.yuv -o output.h264 -w 1920 -h 1080 -c h264 -n 30\n", prog);
	printf("  %s -i input.yuv -o output.h264 -w 1920 -h 1080 -c h264 -n 30 --rc-mode cbr --target-bps 4000000\n", prog);
	printf("  %s -i input.yuv -o output.h264 -w 1920 -h 1080 -c h264 -n 30 --rc-mode vbr --target-bps 4000000 --max-bps 8000000 --min-bps 2000000\n", prog);
}

static int parse_codec_arg(struct test_config *cfg, const char *arg)
{
	if (strncmp(arg, "jpeg", 4) == 0 || strncmp(arg, "mjpeg", 5) == 0) {
		cfg->codec_type = MPP_CODEC_VIDEO_ENCODER_MJPEG;
	} else if (strncmp(arg, "h264", 4) == 0) {
		cfg->codec_type = MPP_CODEC_VIDEO_ENCODER_H264;
	} else {
		loge("Unknown codec type: %s", arg);
		return -1;
	}
	return 0;
}

static int parse_rc_mode_arg(struct test_config *cfg, const char *arg)
{
	if (strncmp(arg, "fixqp", 5) == 0) {
		cfg->rc_mode = MPP_ENC_RC_MODE_FIX_QP;
	} else if (strncmp(arg, "cbr", 3) == 0) {
		cfg->rc_mode = MPP_ENC_RC_MODE_CBR;
	} else if (strncmp(arg, "vbr", 3) == 0) {
		cfg->rc_mode = MPP_ENC_RC_MODE_VBR;
	} else {
		loge("Unknown rc mode: %s", arg);
		return -1;
	}
	return 0;
}

static int parse_qp_arg(const char *arg, const char *name, int *qp_field)
{
	int val = atoi(arg);

	if (val < 0 || val > 51) {
		loge("%s must be between 0 and 51", name);
		return -1;
	}
	*qp_field = val;
	return 0;
}

static int parse_validate_required(struct test_config *cfg, const char *prog)
{
	if (!cfg->input_file || !cfg->output_file || cfg->width <= 0 || cfg->height <= 0) {
		loge("Missing required arguments");
		print_usage(prog);
		return -1;
	}
	return 0;
}

/* Set every configurable field to its default value */
static void parse_args_defaults(struct test_config *cfg)
{
	cfg->codec_type = MPP_CODEC_VIDEO_ENCODER_MJPEG;
	cfg->format = MPP_FMT_YUV420P;
	cfg->frame_count = 1;
	cfg->quality = 85;
	cfg->rc_mode = MPP_ENC_RC_MODE_FIX_QP;
	cfg->target_bps = 4000000;
	cfg->max_bps = 0;
	cfg->min_bps = 0;
	cfg->qp_min = 1;
	cfg->qp_max = 50;
	cfg->qp_init = -1;
	cfg->frame_rate = 30;
	cfg->gop = 30;
	cfg->profile = MPP_ENC_BASELINE;
}

/* Handle one parsed option; returns 0 on success, -1 on error/usage */
static int parse_option(struct test_config *cfg, int opt, const char *prog,
			char *optarg)
{
	switch (opt) {
	case 'i':
		cfg->input_file = optarg;
		break;
	case 'o':
		cfg->output_file = optarg;
		break;
	case 'f':
		cfg->format = parse_fmt(optarg);
		if ((int)cfg->format < 0) {
			loge("unsupport format: %s", optarg);
			return -1;
		}
		logi("output pixel format: %s", pix_fmt_name(cfg->format));
		break;
	case 'w':
		cfg->width = atoi(optarg);
		break;
	case 'h':
		cfg->height = atoi(optarg);
		break;
	case 'c':
		return parse_codec_arg(cfg, optarg);
	case 'n':
		cfg->frame_count = atoi(optarg);
		break;
	case 'q':
		cfg->quality = atoi(optarg);
		if (cfg->quality < 1 || cfg->quality > 100) {
			loge("Quality must be between 1 and 100");
			return -1;
		}
		break;
	case OPT_RC_MODE:
		return parse_rc_mode_arg(cfg, optarg);
	case OPT_TARGET_BPS:
		cfg->target_bps = atoi(optarg);
		break;
	case OPT_MAX_BPS:
		cfg->max_bps = atoi(optarg);
		break;
	case OPT_MIN_BPS:
		cfg->min_bps = atoi(optarg);
		break;
	case OPT_QP_MIN:
		return parse_qp_arg(optarg, "qp-min", &cfg->qp_min);
	case OPT_QP_MAX:
		return parse_qp_arg(optarg, "qp-max", &cfg->qp_max);
	case OPT_QP_INIT:
		return parse_qp_arg(optarg, "qp-init", &cfg->qp_init);
	case OPT_FPS:
		cfg->frame_rate = atoi(optarg);
		if (cfg->frame_rate <= 0) {
			loge("fps must be positive");
			return -1;
		}
		break;
	case OPT_GOP:
		cfg->gop = atoi(optarg);
		if (cfg->gop < 0) {
			loge("gop must be >= 0 (0 = all intra)");
			return -1;
		}
		break;
	case OPT_PROFILE_BP:
		cfg->profile = MPP_ENC_BASELINE;
		break;
	case OPT_PROFILE_MP:
		cfg->profile = MPP_ENC_MAIN_PROFILE;
		break;
	case OPT_PROFILE_HP:
		cfg->profile = MPP_ENC_HIGH_PROFILE;
		break;
	case OPT_HELP:
	default:
		print_usage(prog);
		return -1;
	}
	return 0;
}

static int parse_args(int argc, char *argv[], struct test_config *cfg)
{
	int opt;
	int option_index = 0;

	parse_args_defaults(cfg);

	while ((opt = getopt_long(argc, argv, "i:o:f:w:h:c:n:q:",
				  long_options, &option_index)) != -1) {
		if (parse_option(cfg, opt, argv[0], optarg) < 0)
			return -1;
	}

	return parse_validate_required(cfg, argv[0]);
}

static void release_frame_callback(struct mpp_frame* frame, void* user_data)
{
	// frame buffer is registered in mpp_frame_allocator and only freed
	// when its refcount drops to zero (mpp_frame_free in cleanup)
	logd("release frame callback, pts: %lld", frame->pts);
}

static void log_config_info(struct test_config *cfg)
{
	logi("Input file: %s", cfg->input_file);
	logi("Output file: %s", cfg->output_file);
	logi("Resolution: %dx%d", cfg->width, cfg->height);
	logi("Pixel format: %s", pix_fmt_name(cfg->format));
	logi("Codec type: %s", cfg->codec_type == MPP_CODEC_VIDEO_ENCODER_MJPEG ? "JPEG" : "H264");
	logi("Frame count: %d", cfg->frame_count);
	logi("Quality: %d", cfg->quality);

	if (cfg->codec_type == MPP_CODEC_VIDEO_ENCODER_H264) {
		const char *rc_mode_str[] = {"FIX_QP", "CBR", "VBR"};
		const char *profile_str[] = {"Baseline", "Main", "High"};
		logi("H264 profile: %s", profile_str[cfg->profile]);
		logi("RC mode: %s", rc_mode_str[cfg->rc_mode]);
		if (cfg->rc_mode != MPP_ENC_RC_MODE_FIX_QP) {
			logi("Target bps: %d", cfg->target_bps);
			if (cfg->max_bps > 0)
				logi("Max bps: %d", cfg->max_bps);
			if (cfg->min_bps > 0)
				logi("Min bps: %d", cfg->min_bps);
			logi("QP range: [%d, %d]", cfg->qp_min, cfg->qp_max);
			if (cfg->qp_init >= 0)
				logi("Initial QP: %d", cfg->qp_init);
			logi("Frame rate: %d", cfg->frame_rate);
			if (cfg->gop >= 0)
				logi("GOP (I interval, 0=all-intra): %d", cfg->gop);
		}
	}
}

static int open_io_files(struct test_config *cfg, FILE **input_fp, FILE **output_fp)
{
	*input_fp = fopen(cfg->input_file, "rb");
	if (!*input_fp) {
		loge("Failed to open input file: %s", cfg->input_file);
		return -1;
	}

	*output_fp = fopen(cfg->output_file, "wb");
	if (!*output_fp) {
		loge("Failed to open output file: %s", cfg->output_file);
		fclose(*input_fp);
		*input_fp = NULL;
		return -1;
	}

	return 0;
}

static int setup_frame_buffer(struct mpp_frame *frame, int width, int height,
			      enum mpp_pixel_format format,
			      unsigned char *vir_addr[], int size[])
{
	int buf_width, buf_height;
	int comp = 3;
	int i;

	buf_width = MPP_ALIGN_UP(width, 16);
	buf_height = MPP_ALIGN_UP(height, 16);
	size[0] = buf_width * buf_height;
	if (format == MPP_FMT_NV12 || format == MPP_FMT_NV21) {
		comp = 2;
		size[1] = buf_width * buf_height / 2;
	} else {
		size[1] = size[2] = buf_width * buf_height / 4;
	}

	/*
	 * Allocate through mpp_frame_allocator: the frame is registered in
	 * the ref table (refcount 1, held by this test) and format/stride/
	 * plane fds are all filled in. The encoder frame manager adds one
	 * reference per put_frame and drops it on return (keep-alive), so
	 * this frame stays alive while queued/being encoded.
	 */
	if (mpp_frame_alloc(frame, buf_width, buf_height, format) < 0) {
		loge("Failed to alloc frame buffer via mpp_frame_alloc");
		return -1;
	}

	for (i = 0; i < comp; i++) {
		vir_addr[i] = dmabuf_mmap(frame->buf.fd[i], size[i]);
		if (!vir_addr[i]) {
			loge("Failed to mmap dmabuf %d", i);
			for (i = i - 1; i >= 0; i--) {
				if (vir_addr[i]) {
					dmabuf_munmap(vir_addr[i], size[i]);
					vir_addr[i] = NULL;
				}
			}
			mpp_frame_free(frame);
			return -1;
		}
		dmabuf_sync(frame->buf.fd[i], CACHE_INVALID);
	}

	return 0;
}

static int create_and_config_encoder(struct test_config *cfg,
				     struct mpp_encoder **encoder)
{
	struct encode_config enc_cfg;

	*encoder = mpp_encoder_create(cfg->codec_type);
	if (!*encoder) {
		loge("Failed to create encoder");
		return -1;
	}

	memset(&enc_cfg, 0, sizeof(enc_cfg));
	enc_cfg.packet_buffer_size = 2 * 1024 * 1024;
	enc_cfg.profile = cfg->profile;

	if (mpp_encoder_init(*encoder, &enc_cfg) < 0) {
		loge("Failed to init encoder");
		mpp_encoder_destory(*encoder);
		*encoder = NULL;
		return -1;
	}

	mpp_encoder_set_callback(*encoder, release_frame_callback, NULL);

	if (cfg->codec_type == MPP_CODEC_VIDEO_ENCODER_H264 &&
	    cfg->rc_mode != MPP_ENC_RC_MODE_FIX_QP) {
		struct mpp_enc_h264_rc_mode rc_mode;
		rc_mode.rc_mode = cfg->rc_mode;
		rc_mode.target_bps = cfg->target_bps;
		rc_mode.max_bps = cfg->max_bps > 0 ? cfg->max_bps : cfg->target_bps * 1.2;
		rc_mode.min_bps = cfg->min_bps > 0 ? cfg->min_bps : cfg->target_bps * 0.8;
		rc_mode.min_mb_qp = cfg->qp_min;
		rc_mode.max_mb_qp = cfg->qp_max;
		rc_mode.gop = cfg->gop;
		rc_mode.frame_rate = cfg->frame_rate;
		mpp_encoder_set_parameter(*encoder, ENC_CMD_H264_RC_MODE, &rc_mode);

		if (cfg->qp_init >= 0) {
			mpp_encoder_set_parameter(*encoder, MPP_ENC_SET_QP, &cfg->qp_init);
		}
	}

	if (cfg->codec_type == MPP_CODEC_VIDEO_ENCODER_MJPEG) {
		mpp_encoder_set_parameter(*encoder, ENC_CMD_JPEG_QUALITY, &cfg->quality);
	}

	return 0;
}

/* print fps statistics every 1 second */
#define FPS_INTERVAL_US		1000000

static long long get_now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000000ll + ts.tv_nsec / 1000;
}

static int encode_frames(struct test_config *cfg, struct mpp_encoder *encoder,
			 FILE *input_fp, FILE *output_fp,
			 struct mpp_frame *frame, unsigned char *vir_addr[],
			 int *encoded_count, long long *total_size, int *frame_bits)
{
	struct mpp_packet packet;
	int frame_size = cfg->width * cfg->height * 3 / 2;
	unsigned char *yuv_buffer;
	long long total_start, window_start, now;
	long long io_sum = 0, enc_sum = 0; /* window accumulators (us) */
	struct timeval tv0, tv1;
	int fps_cnt = 0, total_cnt = 0;

	int y_size;
	int comp = 3;
	int i, j;
	int ret;

	if (cfg->format == MPP_FMT_NV12 || cfg->format == MPP_FMT_NV21)
		comp = 2;

	/* YUV420P and NV12/NV21 have the same frame size: W*H*3/2 */
	y_size = cfg->width * cfg->height;
	frame_size = y_size * 3 / 2;

	yuv_buffer = (unsigned char *)malloc(frame_size);
	if (!yuv_buffer) {
		loge("Failed to allocate temp YUV buffer");
		return -1;
	}

	total_start = window_start = get_now_us();

	for (i = 0; i < cfg->frame_count; i++) {
		gettimeofday(&tv0, NULL);
		ret = fread(yuv_buffer, 1, frame_size, input_fp);
		if (ret < frame_size) {
			if (feof(input_fp)) {
				logi("End of input file, encoded %d frames", i);
				break;
			}
			loge("Failed to read YUV frame");
			free(yuv_buffer);
			return -1;
		}

		memcpy(vir_addr[0], yuv_buffer, y_size);
		if (comp == 2) {
			/* NV12/NV21: interleaved UV plane */
			memcpy(vir_addr[1], yuv_buffer + y_size, y_size / 2);
		} else {
			memcpy(vir_addr[1], yuv_buffer + y_size, y_size / 4);
			memcpy(vir_addr[2], yuv_buffer + y_size + y_size / 4, y_size / 4);
		}

		for (j = 0; j < comp; j++)
			dmabuf_sync(frame->buf.fd[j], CACHE_CLEAN);
		gettimeofday(&tv1, NULL);
		io_sum += (tv1.tv_sec - tv0.tv_sec) * 1000000ll +
			  (tv1.tv_usec - tv0.tv_usec);
		/* format/size/stride/fd were filled by mpp_frame_alloc, the
		 * same frame is reused for every encode loop iteration */
		frame->buf.crop_en = 1;
		frame->buf.crop.x = 0;
		frame->buf.crop.y = 0;
		frame->buf.crop.width = cfg->width;
		frame->buf.crop.height = cfg->height;
		frame->pts = i;

		ret = mpp_encoder_put_frame(encoder, frame);
		if (ret < 0) {
			loge("Failed to put frame to encoder");
			free(yuv_buffer);
			return -1;
		}

		gettimeofday(&tv0, NULL);
		time_start(encode);
		ret = mpp_encoder_encode(encoder);
		time_end(encode);
		gettimeofday(&tv1, NULL);
		if (ret < 0) {
			loge("Failed to encode frame %d, ret: %d", i, ret);
			free(yuv_buffer);
			return -1;
		}
		enc_sum += (tv1.tv_sec - tv0.tv_sec) * 1000000ll +
			   (tv1.tv_usec - tv0.tv_usec);
		ret = mpp_encoder_get_packet(encoder, &packet);
		if (ret < 0) {
			loge("Failed to get packet");
			free(yuv_buffer);
			return -1;
		}

		if (packet.size > 0) {
			ret = fwrite(packet.data, 1, packet.size, output_fp);
			if (ret != packet.size) {
				loge("Failed to write output file");
				free(yuv_buffer);
				return -1;
			}
			*total_size += packet.size;
			frame_bits[*encoded_count] = packet.size * 8;
			(*encoded_count)++;
			logi("Frame %d encoded, size: %d bytes", i, packet.size);
		}

		mpp_encoder_put_packet(encoder, &packet);

		/* count frames in wall-clock windows, print every 1 second */
		fps_cnt++;
		total_cnt++;
		now = get_now_us();
		if (now - window_start >= FPS_INTERVAL_US) {
			double fps, avg_fps, fps_enc;
			long long io_avg = fps_cnt ? io_sum / fps_cnt : 0;
			long long enc_avg = fps_cnt ? enc_sum / fps_cnt : 0;

			fps = (double)fps_cnt * 1000000.0 / (double)(now - window_start);
			avg_fps = (double)total_cnt * 1000000.0
				  / (double)(now - total_start);
			/* pure encode throughput: 1e6 / mean encode time */
			fps_enc = enc_avg ? 1000000.0 / (double)enc_avg : 0;
			printf("encode speed info: fps: %.2f, avg_fps: %.2f, "
			       "enc fps: %.2f (io avg %lld us, enc avg %lld us)\n",
			       fps, avg_fps, fps_enc, io_avg, enc_avg);
			window_start = now;
			fps_cnt = 0;
			io_sum = 0;
			enc_sum = 0;
		}
	}

	/* print the remainder of the last partial window */
	now = get_now_us();
	if (fps_cnt > 0 && now > window_start) {
		double fps, avg_fps, fps_enc;
		long long io_avg = fps_cnt ? io_sum / fps_cnt : 0;
		long long enc_avg = fps_cnt ? enc_sum / fps_cnt : 0;

		fps = (double)fps_cnt * 1000000.0 / (double)(now - window_start);
		avg_fps = (double)total_cnt * 1000000.0 / (double)(now - total_start);
		fps_enc = enc_avg ? 1000000.0 / (double)enc_avg : 0;
		printf("encode speed info: frames: %d, fps: %.2f, avg_fps: %.2f, "
		       "enc fps: %.2f (io avg %lld us, enc avg %lld us)\n",
		       fps_cnt, fps, avg_fps, fps_enc, io_avg, enc_avg);
	}

	free(yuv_buffer);
	return 0;
}

static void print_rc_stats(struct test_config *cfg, int encoded_count,
			   long long total_size, int frame_bits[])
{
	double target_bps = cfg->target_bps;
	double actual_avg_bps = (double)total_size * 8.0 *
				cfg->frame_rate / encoded_count;
	double avg_deviation = fabs(actual_avg_bps - target_bps) /
			       target_bps * 100.0;
	int max_frame_bits = frame_bits[0];
	int min_frame_bits = frame_bits[0];
	int max_inter_diff = 0;
	double max_inter_frame_ratio = 0.0;
	int max_instant_bps = frame_bits[0] * cfg->frame_rate;
	int min_instant_bps = frame_bits[0] * cfg->frame_rate;
	int j;

	for (j = 10; j < encoded_count; j++) {
		if ((j % 30) == 0 || (j % 30) == 1)
			continue;
		int instant_bps = frame_bits[j] * cfg->frame_rate;
		int inter_diff = abs(frame_bits[j] - frame_bits[j - 1]);
		double inter_ratio = (double)inter_diff / frame_bits[j - 1] * 100.0;

		if (instant_bps > max_instant_bps)
			max_instant_bps = instant_bps;
		if (instant_bps < min_instant_bps)
			min_instant_bps = instant_bps;
		if (frame_bits[j] > max_frame_bits)
			max_frame_bits = frame_bits[j];
		if (frame_bits[j] < min_frame_bits)
			min_frame_bits = frame_bits[j];
		if (inter_diff > max_inter_diff)
			max_inter_diff = inter_diff;
		if (inter_ratio > max_inter_frame_ratio)
			max_inter_frame_ratio = inter_ratio;
	}

	logi("========== Rate Control Statistics ==========");
	logi("Target bps:      %.0f", target_bps);
	logi("Actual avg bps:  %.0f (deviation: %.2f%%)",
	     actual_avg_bps, avg_deviation);
	logi("Instant bps range: [%d, %d] (fluctuation: %.2f%% ~ +%.2f%% of target)",
	     min_instant_bps, max_instant_bps,
	     (min_instant_bps - target_bps) * 100.0 / target_bps,
	     (max_instant_bps - target_bps) * 100.0 / target_bps);
	logi("Frame bits range:  [%d, %d] (fluctuation: %.2f%% ~ +%.2f%% of target-per-frame)",
	     min_frame_bits, max_frame_bits,
	     (min_frame_bits - target_bps / cfg->frame_rate) * 100.0 /
	     (target_bps / cfg->frame_rate),
	     (max_frame_bits - target_bps / cfg->frame_rate) * 100.0 /
	     (target_bps / cfg->frame_rate));
	logi("Max inter-frame fluctuation: %.2f%% (relative to previous frame)",
	     max_inter_frame_ratio);
	logi("=============================================");
}

int main(int argc, char *argv[])
{
	struct test_config cfg = { 0 };
	struct mpp_encoder *encoder = NULL;
	FILE *input_fp = NULL;
	FILE *output_fp = NULL;
	struct mpp_frame frame;
	unsigned char *vir_addr[3] = {NULL};
	int size[3] = {0};
	int encoded_frame_count = 0;
	long long total_output_size = 0;
	int *frame_bits = NULL;
	int i;
	int ret = -1;

	if (parse_args(argc, argv, &cfg) < 0)
		return -1;

	log_config_info(&cfg);

	/* zeroed so that mpp_frame_free in cleanup is safe when alloc failed */
	memset(&frame, 0, sizeof(frame));

	if (open_io_files(&cfg, &input_fp, &output_fp) < 0)
		return -1;

	if (setup_frame_buffer(&frame, cfg.width, cfg.height, cfg.format,
			       vir_addr, size) < 0)
		goto cleanup;

	if (create_and_config_encoder(&cfg, &encoder) < 0)
		goto cleanup;

	frame_bits = (int *)malloc(cfg.frame_count * sizeof(int));
	if (!frame_bits) {
		loge("Failed to allocate frame bits buffer");
		goto cleanup;
	}

	if (encode_frames(&cfg, encoder, input_fp, output_fp,
			  &frame, vir_addr,
			  &encoded_frame_count, &total_output_size, frame_bits) < 0)
		goto cleanup;

	logi("Encoding completed successfully!");
	logi("Total output file size: %lld bytes (%.2f KB, %.2f MB)",
	     total_output_size,
	     (double)total_output_size / 1024,
	     (double)total_output_size / (1024 * 1024));

	if (cfg.codec_type == MPP_CODEC_VIDEO_ENCODER_H264 &&
	    cfg.rc_mode != MPP_ENC_RC_MODE_FIX_QP &&
	    encoded_frame_count > 0) {
		print_rc_stats(&cfg, encoded_frame_count, total_output_size, frame_bits);
	}

	ret = 0;

cleanup:
	if (encoder)
		mpp_encoder_destory(encoder);
	if (input_fp)
		fclose(input_fp);
	if (output_fp)
		fclose(output_fp);
	if (frame_bits)
		free(frame_bits);
	for (i = 0; i < 3; i++) {
		if (vir_addr[i])
			dmabuf_munmap(vir_addr[i], size[i]);
	}
	/*
	 * Drop our reference (refcount 1 -> 0): the table entry is removed
	 * and mpp_buf_free releases every plane fd of this frame.
	 */
	mpp_frame_free(&frame);

	return ret;
}
