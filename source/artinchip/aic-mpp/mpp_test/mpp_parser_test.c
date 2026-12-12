/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Desc: Generic parser test — demux any supported format, dump raw ES to
 *       file(s).  Supports single-file and batch-directory modes.
 *
 * Usage: parser_test -i <input> [-o <prefix>] [-v] [-a] [-V] [-t <dir>]
 *   -i <file>   input media file
 *   -o <prefix> output file prefix (default: derived from input filename)
 *   -v          dump video ES
 *   -a          dump audio ES
 *   -V          verbose: print first 16 bytes of each dumped frame
 *   -t <dir>    batch mode: process all files in directory
 *   -h          help
 */

#define LOG_TAG "parser_test"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <getopt.h>
#include <inttypes.h>
#include <time.h>

#include "aic_parser.h"
#include "aic_stream.h"
#include "mpp_log.h"
#include "mpp_mem.h"

#define PARSER_FILE_MAX_NUM      128
#define PARSER_FILE_PATH_MAX_LEN 256
#define PACKET_MAX_SIZE          (512 * 1024)

enum {
	DUMP_VIDEO = (1 << 0),
	DUMP_AUDIO = (1 << 1),
};

struct parser_file_list {
	char *file_path[PARSER_FILE_MAX_NUM];
	int file_num;
};

struct parser_context {
	struct aic_parser *parser;
	struct parser_file_list files;
	char out_prefix[256];
	int dump_flags;
	int prefix_from_user;
	int verbose;
	int fd_video;
	int fd_audio;
	int v_frames;
	int a_frames;
};

static const char *vdec_type_str(int type)
{
	switch (type) {
	case MPP_CODEC_VIDEO_DECODER_H264:   return "H264";
	case MPP_CODEC_VIDEO_DECODER_MPEG12: return "MPEG12";
	case MPP_CODEC_VIDEO_DECODER_MPEG4:  return "MPEG4";
	case MPP_CODEC_VIDEO_DECODER_MJPEG:  return "MJPEG";
	default: return "unknown";
	}
}

static const char *vdec_ext(int type)
{
	switch (type) {
	case MPP_CODEC_VIDEO_DECODER_H264:   return ".h264";
	case MPP_CODEC_VIDEO_DECODER_MPEG12: return ".mpeg12";
	case MPP_CODEC_VIDEO_DECODER_MPEG4:  return ".mpeg4";
	default: return ".es";
	}
}

static const char *adec_type_str(int type)
{
	switch (type) {
	case MPP_CODEC_AUDIO_DECODER_MP3: return "MP3";
	case MPP_CODEC_AUDIO_DECODER_AAC: return "AAC";
	default: return "unknown";
	}
}

static const char *adec_ext(int type)
{
	switch (type) {
	case MPP_CODEC_AUDIO_DECODER_MP3: return ".mp3";
	case MPP_CODEC_AUDIO_DECODER_AAC: return ".aac";
	default: return ".pcm";
	}
}

static void make_out_path(char *dst, int size, const char *prefix, const char *ext)
{
	snprintf(dst, size, "%s%s", prefix, ext);
}

static void make_prefix_from_input(char *dst, int size, const char *input)
{
	const char *base;
	char *dot;
	int len;

	/* find filename after last '/' */
	base = strrchr(input, '/');
	base = base ? base + 1 : input;

	len = strlen(base);
	if (len >= size)
		len = size - 1;
	memcpy(dst, base, len);
	dst[len] = '\0';

	/* strip extension */
	dot = strrchr(dst, '.');
	if (dot)
		*dot = '\0';
}

/* ------------------------------------------------------------------ */
/* Output file management                                              */
/* ------------------------------------------------------------------ */

static int open_out(const char *prefix, const char *ext,
		    unsigned char *extra_data, int extra_size)
{
	char path[256];
	int fd;

	make_out_path(path, sizeof(path), prefix, ext);

	fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0666);
	if (fd < 0) {
		loge("open %s failed\n", path);
		return -1;
	}
	if (extra_data && extra_size > 0)
		write(fd, extra_data, extra_size);

	printf("  -> %s\n", path);
	return fd;
}

/* ------------------------------------------------------------------ */
/* Help / options                                                      */
/* ------------------------------------------------------------------ */

static void print_help(const char *prog)
{
	printf("Usage: %s -i <input> [options]\n\n", prog);
	printf("Options:\n"
	       "  -i <file>    input media file (required)\n"
	       "  -o <prefix>  output file prefix (default: derived from input)\n"
	       "  -v           dump video ES\n"
	       "  -a           dump audio ES\n"
	       "  -V           verbose: print first 16 bytes of each frame\n"
	       "  -t <dir>     batch mode: all files in directory\n"
	       "  -h           this help\n\n");
	printf("If neither -v nor -a is given, only media info is printed (no dump).\n\n");
	printf("Output files:  <prefix><codec-ext>\n"
	       "  video:  .h264  .mpeg4  .es(unknown)\n"
	       "  audio:  .mp3   .aac   .es(unknown)\n\n");
	printf("Examples:\n"
	       "  %s -i foo.pmp                  # video only -> foo.h264\n"
	       "  %s -i foo.pmp -a               # audio only -> foo.mp3\n"
	       "  %s -i foo.pmp -v -a            # both\n"
	       "  %s -i foo.pmp -o /tmp/dump -va # -> /tmp/dump.h264 + /tmp/dump.mp3\n"
	       "  %s -i foo.pmp -va -V           # both, verbose\n",
	       prog, prog, prog, prog, prog);
}

/* ------------------------------------------------------------------ */
/* File list builders                                                  */
/* ------------------------------------------------------------------ */

static int read_file(const char *path, struct parser_file_list *files)
{
	int len = strlen(path);

	if (len >= PARSER_FILE_PATH_MAX_LEN) {
		loge("file path too long\n");
		return -1;
	}
	files->file_path[0] = (char *)mpp_alloc(len + 1);
	if (!files->file_path[0])
		return -1;
	strncpy(files->file_path[0], path, len);
	files->file_path[0][len] = '\0';
	files->file_num = 1;
	return 0;
}

static int read_dir(const char *path, struct parser_file_list *files)
{
	struct dirent *ent;
	char *ptr;
	int len;

	DIR *dir = opendir(path);
	if (!dir) {
		loge("opendir %s failed\n", path);
		return -1;
	}

	while ((ent = readdir(dir))) {
		if (!strncmp(ent->d_name, ".", 2) ||
		    !strncmp(ent->d_name, "..", 3))
			continue;

		ptr = strrchr(ent->d_name, '.');
		if (!ptr)
			continue;

		len = strlen(path) + 1 + strlen(ent->d_name);
		if (len >= PARSER_FILE_PATH_MAX_LEN)
			continue;

		files->file_path[files->file_num] =
			(char *)mpp_alloc(len + 1);
		if (!files->file_path[files->file_num])
			continue;

		snprintf(files->file_path[files->file_num], len + 1,
			 "%s/%s", path, ent->d_name);
		files->file_num++;
		if (files->file_num >= PARSER_FILE_MAX_NUM)
			break;
	}
	closedir(dir);
	return 0;
}

static int parse_options(struct parser_context *ctx, int argc, char **argv)
{
	int opt;

	optind = 0;
	while ((opt = getopt(argc, argv, "i:t:o:vaVh")) != -1) {
		switch (opt) {
		case 'i':
			read_file(optarg, &ctx->files);
			break;
		case 't':
			read_dir(optarg, &ctx->files);
			break;
		case 'o':
			strncpy(ctx->out_prefix, optarg,
				sizeof(ctx->out_prefix) - 1);
			ctx->out_prefix[sizeof(ctx->out_prefix) - 1] = '\0';
			ctx->prefix_from_user = 1;
			break;
		case 'v':
			ctx->dump_flags |= DUMP_VIDEO;
			break;
		case 'a':
			ctx->dump_flags |= DUMP_AUDIO;
			break;
		case 'V':
			ctx->verbose = 1;
			break;
		case 'h':
		default:
			print_help(argv[0]);
			return -1;
		}
	}

	if (ctx->files.file_num == 0) {
		print_help(argv[0]);
		return -1;
	}

	return 0;
}

/* ------------------------------------------------------------------ */
/* Media info printing                                                 */
/* ------------------------------------------------------------------ */

static void print_media_info(const char *file,
			     struct aic_parser_av_media_info *info)
{
	printf("%s (%lld bytes)\n", file, (long long)info->file_size);

	if (info->has_video) {
		printf("\tVideo info:\n");
		printf("\t\tdec_type:\t\t%s\n",
		       vdec_type_str(info->video_stream.codec_type));
		printf("\t\twidth x height:\t\t%d x %d\n",
		       info->video_stream.width,
		       info->video_stream.height);
	}
	if (info->has_audio) {
		for (int i = 0; i < info->audio_track_count; i++) {
			printf("\tAudio info:\n");
			printf("\t\tdec_type:\t\t%s\n",
			       adec_type_str(info->audio_stream[i].codec_type));
			printf("\t\tbit_width:\t\t%d\n",
			       info->audio_stream[i].bits_per_sample);
			printf("\t\tnb_channel:\t\t%d\n",
			       info->audio_stream[i].nb_channel);
			printf("\t\tsample_rate:\t\t%d\n",
			       info->audio_stream[i].sample_rate);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Verbose hex dump                                                    */
/* ------------------------------------------------------------------ */

static void print_verbose(struct aic_parser_packet *pkt, int frame_no)
{
	int n = pkt->size < 16 ? pkt->size : 16;
	unsigned char *d = (unsigned char *)pkt->data;

	printf("[%c-frame %4d] size=%6d pts=%lld first=",
	       pkt->type == MPP_MEDIA_TYPE_VIDEO ? 'v' : 'a',
	       frame_no, pkt->size, (long long)pkt->pts);
	for (int i = 0; i < n; i++)
		printf("%02x", d[i]);
	printf("\n");
}

/* ------------------------------------------------------------------ */
/* Demux loop                                                          */
/* ------------------------------------------------------------------ */

static void process_one_file(struct parser_context *ctx,
			     struct aic_parser_av_media_info *info)
{
	struct aic_parser_packet packet;
	char *buffer;
	int ret;

	buffer = (char *)mpp_alloc(PACKET_MAX_SIZE);
	if (!buffer) {
		loge("mpp_alloc buffer failed\n");
		return;
	}

	memset(&packet, 0, sizeof(packet));

	while (1) {
		ret = aic_parser_peek(ctx->parser, &packet);
		if (ret == PARSER_EOS) {
			printf("EOS reached.\n");
			break;
		}
		if (ret != PARSER_OK) {
			struct timespec ts = { .tv_sec = 0, .tv_nsec = 5000000 };
			nanosleep(&ts, NULL);
			continue;
		}

		if (packet.size > PACKET_MAX_SIZE) {
			loge("packet too large: %d, skip\n", packet.size);
			packet.data = mpp_alloc(packet.size);
			if (packet.data) {
				aic_parser_read(ctx->parser, &packet);
				mpp_free(packet.data);
			}
			continue;
		}

		packet.data = buffer;
		ret = aic_parser_read(ctx->parser, &packet);
		if (ret != PARSER_OK) {
			struct timespec ts = { .tv_sec = 0, .tv_nsec = 5000000 };
			nanosleep(&ts, NULL);
			continue;
		}

		if (packet.type == MPP_MEDIA_TYPE_VIDEO &&
		    (ctx->dump_flags & DUMP_VIDEO) && ctx->fd_video >= 0) {
			write(ctx->fd_video, packet.data, packet.size);
			ctx->v_frames++;
			if (ctx->verbose)
				print_verbose(&packet, ctx->v_frames);
		}
		if (packet.type == MPP_MEDIA_TYPE_AUDIO &&
		    (ctx->dump_flags & DUMP_AUDIO) && ctx->fd_audio >= 0) {
			write(ctx->fd_audio, packet.data, packet.size);
			ctx->a_frames++;
			if (ctx->verbose)
				print_verbose(&packet, ctx->a_frames);
		}

		if (packet.flag & PACKET_EOS)
			break;
	}

	printf("Done: %d video, %d audio frames.\n",
	       ctx->v_frames, ctx->a_frames);
	mpp_free(buffer);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
	struct parser_context *ctx;
	struct aic_parser_av_media_info info;
	int i;

	ctx = (struct parser_context *)mpp_alloc(sizeof(*ctx));
	if (!ctx) {
		loge("mpp_alloc failed\n");
		return -1;
	}
	memset(ctx, 0, sizeof(*ctx));
	ctx->fd_video = -1;
	ctx->fd_audio = -1;

	if (parse_options(ctx, argc, argv))
		goto exit;

	for (i = 0; i < ctx->files.file_num; i++) {
		const char *input = ctx->files.file_path[i];

		ctx->parser = NULL;
		if (aic_parser_create((unsigned char *)input,
				      &ctx->parser) < 0) {
			loge("aic_parser_create %s failed\n", input);
			continue;
		}

		if (aic_parser_init(ctx->parser)) {
			loge("aic_parser_init failed\n");
			goto next_file;
		}

		memset(&info, 0, sizeof(info));
		if (aic_parser_get_media_info(ctx->parser, &info)) {
			loge("aic_parser_get_media_info failed\n");
			goto next_file;
		}

		print_media_info(input, &info);

		/* determine output prefix */
		if (!ctx->out_prefix[0])
			make_prefix_from_input(ctx->out_prefix,
					       sizeof(ctx->out_prefix),
					       input);

		/* open output files */
		if (ctx->dump_flags & DUMP_VIDEO && info.has_video) {
			ctx->fd_video = open_out(ctx->out_prefix,
				vdec_ext(info.video_stream.codec_type),
				info.video_stream.extra_data,
				info.video_stream.extra_data_size);
		}
		if (ctx->dump_flags & DUMP_AUDIO && info.has_audio) {
			ctx->fd_audio = open_out(ctx->out_prefix,
				adec_ext(info.audio_stream[0].codec_type),
				info.audio_stream[0].extra_data,
				info.audio_stream[0].extra_data_size);
		}

		ctx->v_frames = 0;
		ctx->a_frames = 0;
		process_one_file(ctx, &info);

		/* close outputs */
		if (ctx->fd_video >= 0) { close(ctx->fd_video); ctx->fd_video = -1; }
		if (ctx->fd_audio >= 0) { close(ctx->fd_audio); ctx->fd_audio = -1; }

next_file:
		aic_parser_destroy(ctx->parser);
		ctx->parser = NULL;
		if (!ctx->prefix_from_user)
			ctx->out_prefix[0] = '\0'; /* reset auto prefix for next file */
	}

exit:
	for (i = 0; i < ctx->files.file_num; i++)
		mpp_free(ctx->files.file_path[i]);
	mpp_free(ctx);
	return 0;
}
