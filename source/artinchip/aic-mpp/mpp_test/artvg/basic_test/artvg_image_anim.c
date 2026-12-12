/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * ArtVG image animation test: decode a PNG to ARGB_8888, animate affine /
 * projective parameters continuously, present through mpp_disp with double
 * buffering.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <getopt.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>

#include "artvg.h"
#include "vg_drm.h"
#include "mpp_decoder.h"
#include "mpp_dec_type.h"
#include "dma_allocator.h"
#include "frame_allocator.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DEFAULT_DRM     "/dev/dri/card0"

#define LUT_MODE        5
#define LUT_BLOCK       ARTVG_PROJECTIVE_LUT_BLOCK_16X16
#define OUT_BLK         ARTVG_PROJECTIVE_OUT_BLK_MODE_16X16

#define FRAME_REPORT    120

enum anim_mode {
    MODE_AFFINE = 0,
    MODE_PROJECTIVE,
    MODE_BOTH,
};

/* ---------------- decoder frame allocator ---------------- */
struct ext_alloc {
    struct frame_allocator base;
    struct mpp_frame *frame;
    int dma_fd;
    int allocated;
};

static int alloc_frame_buffer(struct frame_allocator *p, struct mpp_frame *frame,
                              int stride_bytes, int height, enum mpp_pixel_format format)
{
    struct ext_alloc *impl = (struct ext_alloc *)p;
    struct mpp_buf *buf = &impl->frame->buf;

    if (!impl->allocated) {
        int bpp = 4;

        if (format == MPP_FMT_RGB_888 || format == MPP_FMT_BGR_888)
            bpp = 3;
        else if (format == MPP_FMT_RGB_565 || format == MPP_FMT_BGR_565)
            bpp = 2;

        memset(buf, 0, sizeof(*buf));
        /* the first argument is the byte stride, not the pixel width */
        buf->size.width = stride_bytes / bpp;
        buf->size.height = height;
        buf->format = format;
        buf->stride[0] = stride_bytes;
        if (mpp_buf_alloc(impl->dma_fd, buf) != 0) {
            printf("[ERR] mpp_buf_alloc failed\n");
            return -1;
        }
        impl->allocated = 1;
    }

    memcpy(frame, impl->frame, sizeof(*frame));
    return 0;
}

static int free_frame_buffer(struct frame_allocator *p, struct mpp_frame *frame)
{
    (void)p;
    (void)frame;
    return 0;
}

static int close_allocator(struct frame_allocator *p)
{
    free(p);
    return 0;
}

static struct alloc_ops g_alloc_ops = {
    .alloc_frame_buffer = alloc_frame_buffer,
    .free_frame_buffer = free_frame_buffer,
    .close_allocator = close_allocator,
};

static double now_sec(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void usage(const char *prog)
{
    printf("Usage: %s -i image.png [-m affine|projective|both] "
           "[-f fps] [-d sec]\n", prog);
}

/* ---------------- PNG decode ---------------- */
static int decode_png(const char *path, struct mpp_frame *out)
{
    struct ext_alloc *impl = NULL;
    struct mpp_decoder *dec = NULL;
    static struct mpp_frame alloc_frame;
    struct mpp_packet packet;
    struct decode_config config;
    int dma_fd = -1;
    int ret = -1;
    long len;
    FILE *fp;

    fp = fopen(path, "rb");
    if (!fp) {
        printf("[ERR] cannot open %s\n", path);
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (len <= 0)
        goto out;

    dma_fd = dmabuf_device_open();
    if (dma_fd < 0) {
        printf("[ERR] dmabuf_device_open failed\n");
        goto out;
    }

    impl = calloc(1, sizeof(*impl));
    if (!impl)
        goto out;
    memset(&alloc_frame, 0, sizeof(alloc_frame));
    impl->frame = &alloc_frame;
    impl->dma_fd = dma_fd;
    impl->base.ops = &g_alloc_ops;

    dec = mpp_decoder_create(MPP_CODEC_VIDEO_DECODER_PNG);
    if (!dec) {
        printf("[ERR] mpp_decoder_create failed\n");
        goto out;
    }

    memset(&config, 0, sizeof(config));
    config.bitstream_buffer_size = (int)((len + 1023) & ~1023);
    config.packet_count = 1;
    /* The ArtVG path requires a 32-bit source format. */
    config.pix_fmt = MPP_FMT_ARGB_8888;

    mpp_decoder_control(dec, MPP_DEC_INIT_CMD_SET_EXT_FRAME_ALLOCATOR, &impl->base);
    if (mpp_decoder_init(dec, &config) != 0) {
        printf("[ERR] mpp_decoder_init failed\n");
        goto out;
    }

    memset(&packet, 0, sizeof(packet));
    if (mpp_decoder_get_packet(dec, &packet, (int)len) != 0)
        goto out;
    fread(packet.data, 1, (size_t)len, fp);
    packet.size = (int)len;
    packet.flag = PACKET_FLAG_EOS;
    mpp_decoder_put_packet(dec, &packet);

    if (mpp_decoder_decode(dec) < 0)
        goto out;

    memset(out, 0, sizeof(*out));
    if (mpp_decoder_get_frame(dec, out) != 0)
        goto out;

    printf("[DEC] %dx%d, format %d, fd %d\n",
           out->buf.size.width, out->buf.size.height,
           out->buf.format, out->buf.fd[0]);
    ret = 0;

out:
    /* decoder / allocator / dma_fd stay alive: the frame belongs to them */
    if (fp)
        fclose(fp);
    return ret;
}

/* ArtVG expects MPP_PHY_ADDR buffers (same as the LVGL artvg backend). */
static int buf_to_phy(struct mpp_buf *buf)
{
    uint32_t phy = 0;

    if (!buf || buf->fd[0] < 0)
        return -1;
    if (ioctl(buf->fd[0], DMA_BUF_IOCTL_GET_PHY_ADDR, &phy) < 0)
        return -1;

    buf->buf_type = MPP_PHY_ADDR;
    buf->phy_addr[0] = phy;
    buf->phy_addr[1] = 0;
    buf->phy_addr[2] = 0;
    return 0;
}

/* ---------------- animation matrix ----------------
 * angle: +-12 deg / 8 s, scale: fit*(1+-0.10) / 6 s,
 * translate: +-70/+-40 px / 10/12 s, perspective: +-0.22 / 9/11 s.
 */
static void build_matrix(artvg_matrix_t *m, double t, int projective,
                         int src_w, int src_h, int dst_w, int dst_h)
{
    const double w = 2.0 * M_PI;
    float angle = 12.0f * (float)sin(w * t / 8.0);
    float dx = 70.0f * (float)sin(w * t / 10.0);
    float dy = 40.0f * (float)cos(w * t / 12.0);
    float fit = fminf((float)dst_w / (float)src_w,
                      (float)dst_h / (float)src_h);
    float base = fit * 0.90f;
    float scale = base * (1.0f + 0.10f * (float)sin(w * t / 6.0));
    float cx = (float)src_w * 0.5f;
    float cy = (float)src_h * 0.5f;
    float px = 0.0f;
    float py = 0.0f;
    float wc, tx, ty;

    /* The perspective row acts on source pixels: without dividing by the
     * source size the horizon falls into the LUT grid and the table is
     * refused. */
    if (projective) {
        px = 0.22f * (float)sin(w * t / 9.0) / (float)src_w;
        py = 0.22f * (float)cos(w * t / 11.0) / (float)src_h;
    }

    /* Keep the image center on the screen center plus the motion offset;
     * the perspective divide moves it, so compensate with w at the center. */
    wc = 1.0f + px * cx * scale + py * cy * scale;
    tx = (float)dst_w * 0.5f + dx - (cx * scale) / wc;
    ty = (float)dst_h * 0.5f + dy - (cy * scale) / wc;

    /* Matrices post-multiply (m = m * X), so transforms apply right to
     * left: rotate about the image center, then scale, then perspective,
     * then translate. */
    artvg_matrix_identity(m);
    artvg_matrix_translate(tx, ty, m);
    if (projective)
        artvg_matrix_perspective(px, py, m);
    artvg_matrix_scale(scale, scale, m);
    artvg_matrix_translate(cx, cy, m);
    artvg_matrix_rotate(angle, m);
    artvg_matrix_translate(-cx, -cy, m);
}

/* ---------------- test flow ---------------- */
struct anim_opts {
    const char *input;
    enum anim_mode mode;
    int fps;                /* 0: follow page flip */
    double duration;
};

struct frame_stats {
    uint64_t frames;
    int failed;
    int lut_fallbacks;      /* projective frames drawn as affine */
    double total_render;    /* VG draw time, flip excluded */
    double total_flip;
    double worst_render;
};

static const char *mode_name(enum anim_mode mode)
{
    switch (mode) {
    case MODE_AFFINE:
        return "affine";
    case MODE_PROJECTIVE:
        return "projective";
    default:
        return "both";
    }
}

static int parse_options(int argc, char **argv, struct anim_opts *opts)
{
    static const struct option long_options[] = {
        {"input",    required_argument, 0, 'i'},
        {"mode",     required_argument, 0, 'm'},
        {"fps",      required_argument, 0, 'f'},
        {"duration", required_argument, 0, 'd'},
        {"help",     no_argument,       0, 'h'},
        {0, 0, 0, 0}
    };
    int opt;

    while ((opt = getopt_long(argc, argv, "i:m:f:d:h", long_options, NULL)) != -1) {
        switch (opt) {
        case 'i':
            opts->input = optarg;
            break;
        case 'm':
            if (!strncmp(optarg, "affine", strlen("affine") + 1)) {
                opts->mode = MODE_AFFINE;
            } else if (!strncmp(optarg, "projective", strlen("projective") + 1)) {
                opts->mode = MODE_PROJECTIVE;
            } else if (!strncmp(optarg, "both", strlen("both") + 1)) {
                opts->mode = MODE_BOTH;
            } else {
                usage(argv[0]);
                return -1;
            }
            break;
        case 'f':
            opts->fps = atoi(optarg);
            if (opts->fps < 0)
                opts->fps = 0;
            break;
        case 'd':
            opts->duration = atof(optarg);
            break;
        case 'h':
        default:
            usage(argv[0]);
            return (opt == 'h') ? 1 : -1;
        }
    }

    if (!opts->input) {
        printf("[ERR] -i/--input is required\n");
        usage(argv[0]);
        return -1;
    }

    return 0;
}

static int init_resources(const struct anim_opts *opts, struct mpp_frame *frame,
                          artvg_t **vg, drm_dev_t *drm, struct mpp_buf dst[2])
{
    if (decode_png(opts->input, frame) != 0)
        return -1;

    if (frame->buf.size.width <= 0 || frame->buf.size.height <= 0 ||
        buf_to_phy(&frame->buf) != 0) {
        printf("[ERR] invalid decoded frame\n");
        return -1;
    }

    *vg = artvg_create();
    if (!*vg) {
        printf("[ERR] artvg_create failed\n");
        return -1;
    }

    memset(drm, 0, sizeof(*drm));
    if (drm_device_open(drm, DEFAULT_DRM, -1) != 0) {
        printf("[ERR] drm_device_open failed\n");
        return -1;
    }

    /* drm_buffer_to_mpp_buffer() leaves crop_en/crop/flags/phy_addr
     * uninitialised; get_crop_rect() reads crop_en, so a stale value there
     * programs an invalid rect and the batch never completes. */
    memset(dst, 0, 2 * sizeof(dst[0]));
    for (int i = 0; i < 2; i++) {
        if (drm_buffer_to_mpp_buffer(drm, i, &dst[i]) != 0 ||
            artvg_add_dma_buf(*vg, &dst[i]) != ARTVG_SUCCESS) {
            printf("[ERR] dst%u setup failed\n", i);
            return -1;
        }
    }
    printf("[DRM] screen %dx%d\n", drm->width, drm->height);

    return 0;
}

static int draw_frame(artvg_t *vg, struct mpp_buf *src, struct mpp_buf *dst,
                      artvg_ctrl_t *ctrl, artvg_transform_edge_t *edge,
                      double elapsed, int proj, uint64_t frame_no,
                      int *lut_fallbacks, double *flush_ms, double *wait_ms)
{
    artvg_matrix_t m;
    artvg_projective_t *lut = NULL;
    artvg_error_t err;

    build_matrix(&m, elapsed, proj,
                 (int)src->size.width, (int)src->size.height,
                 (int)dst->size.width, (int)dst->size.height);

    if (proj) {
        /* the hardware reads the LUT while the batch runs, so it is
         * released only after artvg_wait_finish() below */
        lut = artvg_projective_allocate(vg, &m, edge,
                                        (artvg_projective_lut_mode_t)LUT_MODE,
                                        LUT_BLOCK, OUT_BLK,
                                        (int)dst->size.width,
                                        (int)dst->size.height);
        if (!lut) {
            /* LUT refused this matrix: draw the affine part instead of
             * handing a projective matrix to artvg_affine().  Report it
             * instead of failing silently -- the projective path was not
             * exercised, so the run must not count as a clean pass. */
            if ((*lut_fallbacks)++ == 0)
                printf("[WARN] projective LUT refused (frame %llu), "
                       "drawing affine fallback\n",
                       (unsigned long long)frame_no);
            artvg_matrix_t ma;

            build_matrix(&ma, elapsed, 0,
                         (int)src->size.width, (int)src->size.height,
                         (int)dst->size.width, (int)dst->size.height);
            err = artvg_affine(vg, src, dst, NULL, &ma, ctrl, edge);
        } else {
            err = artvg_projective(vg, src, dst, ctrl, lut);
        }
    } else {
        err = artvg_affine(vg, src, dst, NULL, &m, ctrl, edge);
    }

    if (err != ARTVG_SUCCESS) {
        printf("[ERR] draw failed: %d (frame %llu)\n", err,
               (unsigned long long)frame_no);
        if (lut)
            artvg_projective_free(vg, lut);
        return -1;
    }

    double t_flush = now_sec();
    artvg_error_t fl = artvg_flush(vg);

    *flush_ms = (now_sec() - t_flush) * 1000.0;
    artvg_error_t wt = fl == ARTVG_SUCCESS ? artvg_wait_finish(vg) : fl;
    *wait_ms = (now_sec() - t_flush) * 1000.0 - *flush_ms;

    if (lut)
        artvg_projective_free(vg, lut);

    if (fl != ARTVG_SUCCESS || wt != ARTVG_SUCCESS) {
        printf("[ERR] flush/wait failed (frame %llu)\n",
               (unsigned long long)frame_no);
        return -1;
    }

    return 0;
}

static void print_summary(const struct anim_opts *opts, const struct mpp_buf *src,
                          const drm_dev_t *drm, const struct frame_stats *stats,
                          double wall)
{
    printf("\n=== ArtVG Image Animation Test Result ===\n");
    printf("  mode              : %s\n", mode_name(opts->mode));
    printf("  source            : %ux%u\n", src->size.width, src->size.height);
    printf("  screen            : %dx%d\n", drm->width, drm->height);
    printf("  total frames      : %llu\n", (unsigned long long)stats->frames);
    printf("  total failed      : %d\n", stats->failed);
    printf("  projective LUT fallbacks: %d\n", stats->lut_fallbacks);
    if (stats->frames > 0) {
        double avg_render = stats->total_render / (double)stats->frames * 1000.0;

        printf("  total render time : %.3f s\n", stats->total_render);
        printf("  average render time: %.2f ms (worst %.2f ms)\n",
               avg_render, stats->worst_render);
        printf("  render throughput : %.2f fps (flip excluded)\n",
               stats->total_render > 0.0 ? (double)stats->frames / stats->total_render : 0.0);
        printf("  average flip time : %.2f ms\n",
               stats->total_flip / (double)stats->frames * 1000.0);
        printf("  wall time         : %.3f s (average frame interval %.2f ms)\n",
               wall, wall / (double)stats->frames * 1000.0);
    }
}

/* ---------------- main ---------------- */
int main(int argc, char **argv)
{
    struct anim_opts opts = {
        .input = NULL,
        .mode = MODE_BOTH,
        .fps = 0,
        .duration = 0.0,
    };
    struct frame_stats stats = {0};
    struct mpp_frame frame;
    struct mpp_buf dst[2];
    struct mpp_buf src;
    artvg_t *vg = NULL;
    drm_dev_t drm;
    artvg_ctrl_t ctrl;
    artvg_transform_edge_t edge;
    int idx = 0;
    double t0, wall;
    int ret;

    ret = parse_options(argc, argv, &opts);
    if (ret != 0)
        return ret > 0 ? 0 : -1;

    printf("=== ArtVG Image Animation Test ===\n");
    printf("  input: %s, mode: %s, fps: %s, duration: %.1fs\n",
           opts.input, mode_name(opts.mode),
           opts.fps > 0 ? "fixed" : "vsync", opts.duration);

    if (init_resources(&opts, &frame, &vg, &drm, dst) != 0)
        return -1;
    src = frame.buf;

    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.alpha_en = 0;

    /* The edge fill rewrites everything the quad does not cover, so one VG
     * call per frame is enough and no separate clear is needed. */
    memset(&edge, 0, sizeof(edge));
    edge.fill_en = 1;
    edge.fill_color = 0xFF000000;
    edge.pad_mode = ARTVG_PAD_MODE_FIXED_COLOR;

    t0 = now_sec();
    while (1) {
        double elapsed = now_sec() - t0;
        double flush_ms = 0.0;
        double wait_ms = 0.0;
        double flip_ms;
        int proj;

        if (opts.duration > 0.0 && elapsed >= opts.duration)
            break;

        proj = (opts.mode == MODE_PROJECTIVE) ||
               (opts.mode == MODE_BOTH && ((stats.frames / 120) & 1));

        if (draw_frame(vg, &src, &dst[idx], &ctrl, &edge, elapsed, proj,
                       stats.frames, &stats.lut_fallbacks,
                       &flush_ms, &wait_ms) != 0) {
            stats.failed = 1;
            break;
        }

        double t_flip = now_sec();

        if (drm_buffer_flush(&drm, idx) != 0 || drm_wait_vsync(&drm) != 0) {
            printf("[ERR] present failed (frame %llu)\n",
                   (unsigned long long)stats.frames);
            stats.failed = 1;
            break;
        }
        flip_ms = (now_sec() - t_flip) * 1000.0;

        stats.total_render += (flush_ms + wait_ms) / 1000.0;
        stats.total_flip += flip_ms / 1000.0;
        if (flush_ms + wait_ms > stats.worst_render)
            stats.worst_render = flush_ms + wait_ms;

        if ((stats.frames % FRAME_REPORT) == 0)
            printf("[FRM] %llu idx=%d vg=%.2fms (flush=%.2f wait=%.2f) flip=%.2fms\n",
                   (unsigned long long)stats.frames, idx, flush_ms + wait_ms,
                   flush_ms, wait_ms, flip_ms);

        idx ^= 1;
        stats.frames++;

        if (opts.fps > 0) {
            double next = t0 + (double)stats.frames / (double)opts.fps;
            double now = now_sec();

            if (next > now)
                usleep((useconds_t)((next - now) * 1e6));
        }
    }

    wall = now_sec() - t0;

    /* A refused projective LUT means the mode under test was not exercised. */
    if (stats.lut_fallbacks > 0)
        stats.failed = 1;

    print_summary(&opts, &src, &drm, &stats, wall);

    drm_device_close(&drm);
    artvg_destroy(vg);

    return stats.failed ? -1 : 0;
}
