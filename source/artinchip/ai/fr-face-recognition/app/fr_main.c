// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 *
 * Face recognition policy on the common camera/display framework.
 * Device, capture, display and the main lifecycle live in common/video
 * (video_app.c); inference, recognition, control and OSD live in face_e2e.c.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>

#include "video_app.h"
#include "video_plane.h"
#include "frame_io.h"
#include "face_e2e.h"
#include "face_e2e_core.h"
#include "face_artvg.h"
#include "ai_debug.h"

#define FR_REVIEW_INDEX 45U

/* Model state. start/stop run on the VIN 0 capture thread; failed is also
 * polled by other capture waits, so the flags are atomic. */
static struct {
    _Atomic int face_started, artvg_started, failed;
} fr;

/* VIN 0 frame size negotiated by common/video, which has already checked that
 * the format is compact two-plane NV16. Set in fr_start(), before capture. */
static int fr_width, fr_height;

/* Debug-only options (AI_DEBUG builds); VIN 0 only. */
struct fr_capture {
    const char *bench, *capture_path, *replay_path, *sweep_hz, *review_path;
    int infer_1fps, display_10fps, submit_10fps, preprocess_cpu;
    struct vt_source source;
    struct vt_sink sink;
    struct vt_replay replay;
    uint64_t sweep_period_ns, next_infer_ns;
    float *bench_output;
    unsigned long long bench_success;
};
static struct fr_capture capture;

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ULL + (uint64_t)t.tv_nsec;
}

/* Unset keeps normal submission; zero keeps preview without inference.
 * Invalid or negative values fail rather than silently disabling inference. */
static int fr_sweep_period(const char *text, uint64_t *period)
{
    char *end;
    double rate, ns;

    *period = 0;
    if (!text)
        return 0;
    errno = 0;
    rate = strtod(text, &end);
    if (errno || end == text || *end || !isfinite(rate) || rate < 0)
        goto invalid;
    if (rate == 0)
        return 0;
    ns = 1000000000.0 / rate;
    if (!isfinite(ns) || ns >= 0x1p64)
        goto invalid;
    *period = ns < 1.0 ? 1 : (uint64_t)ns;
    return 0;
invalid:
    fprintf(stderr, "Invalid FR_SWEEP_YUNET_HZ: require a finite nonnegative rate\n");
    errno = EINVAL;
    return -1;
}

/* Keep the deadline phase without iterating through missed periods. */
static int fr_sweep_advance(uint64_t *next, uint64_t now, uint64_t period)
{
    uint64_t base = *next ? *next : now;
    uint64_t step = period - (now - base) % period;

    if (step > UINT64_MAX - now) {
        errno = EOVERFLOW;
        return -1;
    }
    *next = now + step;
    return 0;
}

/* Read (replay) or write (capture/review) one compact NV16 frame. */
static int fr_frame_io(struct video_plane *p, struct vt_source *source, struct vt_sink *sink)
{
    uint64_t access = source ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ;
    struct dma_buf_sync sync = {access | DMA_BUF_SYNC_START};
    struct vt_nv16 frame = {(size_t)fr_width, (size_t)fr_height,
        {{p[0].vaddr, (size_t)fr_width, p[0].len}, {p[1].vaddr, (size_t)fr_width, p[1].len}}};
    int rc = -1, started = 0;

    if (vt_nv16_validate(&frame))
        return -1;
    for (; started < 2; ++started)
        if (ioctl(p[started].fd, DMA_BUF_IOCTL_SYNC, &sync) < 0)
            goto done;
    if (source) {
        rc = vt_source_read(source, &frame, &capture.replay);
        /* Exhausted input fails rather than silently using camera bytes. */
        if (rc == 0) {
            errno = ENODATA;
            rc = -1;
        } else if (rc == 1) {
            rc = 0;
        }
    } else {
        rc = vt_sink_write(sink, &frame);
    }
done:
    sync.flags = access | DMA_BUF_SYNC_END;
    while (started)
        if (ioctl(p[--started].fd, DMA_BUF_IOCTL_SYNC, &sync) < 0)
            rc = -1;
    return rc;
}

static int fr_cpu_benchmark(struct video_plane *p, float *out)
{
    struct dma_buf_sync sync = {DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START};
    int acquired = 0, rc = -1;

    for (; acquired < 2; acquired++)
        if (ioctl(p[acquired].fd, DMA_BUF_IOCTL_SYNC, &sync) < 0)
            goto done;
    rc = fr_nv16_to_bgr_nchw((const uint8_t *)p[0].vaddr, (const uint8_t *)p[1].vaddr,
                             fr_width, fr_height,
                             out, FR_YUNET_SIZE, FR_YUNET_SIZE);
done:
    sync.flags = DMA_BUF_SYNC_READ | DMA_BUF_SYNC_END;
    while (acquired)
        if (ioctl(p[--acquired].fd, DMA_BUF_IOCTL_SYNC, &sync) < 0)
            rc = -1;
    return rc;
}

static int fr_start(int width, int height)
{
    const char *bench = ai_debug_env("FR_BENCH_PREPROCESS");

    fr_width = width;
    fr_height = height;
    if (bench) {
        if (strcmp(bench, "artvg"))
            return 0;
        if (fr_artvg_init(width, height) < 0)
            return -1;
        fr.artvg_started = 1;
        return 0;
    }
    if (ai_debug_env("FR_CAPTURE_NV16"))
        return 0;
    if (face_e2e_start(width, height) == 0) {
        fr.face_started = 1;
        return 0;
    }
    if (ai_debug_env("FR_ALLOW_CAMERA_ONLY")) {
        printf("[FACE] inference disabled; camera-only mode enabled\n");
        return 0;
    }
    fprintf(stderr, "FD/FR initialization failed\n");
    return -1;
}

static void fr_stop(void)
{
    if (fr.face_started && face_e2e_stop() < 0)
        fr.failed = 1;
    fr.face_started = 0;
    if (fr.artvg_started)
        fr_artvg_destroy();
    fr.artvg_started = 0;
}

static int fr_failed(void)
{
    return fr.failed || (fr.face_started && face_e2e_failed());
}

static int fr_capture_begin(const struct video_capture_info *info, void **state)
{
    struct fr_capture *s = &capture;

    *state = NULL;
    if (info->out_to_file)
        return 0;
    if (info->dev_id != 0) {
        fprintf(stderr, "FR supports exactly one VIN device; use -n 1\n");
        return -1;
    }
    memset(s, 0, sizeof(*s));
    s->source = (struct vt_source)VT_SOURCE_INIT;
    s->sink = (struct vt_sink)VT_SINK_INIT;
    *state = s; /* capture_end runs even if the setup below fails */
    s->bench = ai_debug_env("FR_BENCH_PREPROCESS");
    s->capture_path = ai_debug_env("FR_CAPTURE_NV16");
    s->replay_path = ai_debug_env("FR_REPLAY_NV16");
    s->review_path = ai_debug_env("FR_REVIEW_FRAME");
    s->sweep_hz = ai_debug_env("FR_SWEEP_YUNET_HZ");
    s->infer_1fps = ai_debug_env("FR_INFER_1FPS") != NULL;
    s->display_10fps = ai_debug_env("FR_DISPLAY_10FPS") != NULL;
    s->submit_10fps = ai_debug_env("FR_SUBMIT_10FPS") != NULL;
    s->preprocess_cpu = ai_debug_env("FR_PREPROCESS_CPU") != NULL;
    if (fr_sweep_period(s->sweep_hz, &s->sweep_period_ns))
        return -1;
    if (vt_source_open(&s->source, s->replay_path, (size_t)fr_width, (size_t)fr_height,
                       ai_debug_env("FR_REPLAY_LOOP") != NULL))
        return -1;
    if (vt_sink_open(&s->sink, s->capture_path, &s->source))
        return -1;
    if (s->bench) {
        s->bench_output = malloc(3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float));
        if (!s->bench_output)
            return -1;
    }
    return 0;
}

static void fr_capture_end(void *state, int rc)
{
    struct fr_capture *s = state;

    if (!s)
        return;
    if (!rc && s->bench)
        printf("[PREPROCESS_AB] mode=%s count=%llu output_last=%.1f\n", s->bench,
               s->bench_success, s->bench_success ? s->bench_output[0] : 0.0);
    free(s->bench_output);
    s->bench_output = NULL;
    if (vt_source_close(&s->source) || vt_sink_close(&s->sink))
        fr.failed = 1;
}

static void fr_submit(struct fr_capture *s, struct video_plane *p, uint32_t i)
{
    if (s->preprocess_cpu)
        face_e2e_submit(p, i);
    else
        face_e2e_submit_artvg(p, i);
}

static int fr_process(void *state, const struct video_capture_info *info,
                      struct video_plane *p, uint32_t i,
                      struct video_frame_effect *effect)
{
    struct fr_capture *s = state;
    uint64_t begin;

    if (!s)
        return 0;
    effect->skip_display = s->display_10fps && i % 5U >= 2U;
    if (s->source.fd >= 0 && fr_frame_io(p, &s->source, NULL))
        return -1;
    if (s->sink.fd >= 0) {
        if (fr_frame_io(p, NULL, &s->sink))
            return -1;
        fprintf(stderr, "[CAPTURE] frame=%u/%u\n", i + 1, info->frame_limit);
        return 0; /* capture-only: no inference */
    }

    begin = now_ns();
    if (s->bench) {
        int ok = 0;
        if (!strcmp(s->bench, "cpu"))
            ok = fr_cpu_benchmark(p, s->bench_output) == 0;
        else if (!strcmp(s->bench, "artvg"))
            ok = fr_artvg_resize_nv16(0, p) == 0 &&
                 fr_artvg_read_bgr_nchw(0, s->bench_output) == 0;
        if (!ok)
            return -1;
        ++s->bench_success;
    } else if (!fr.face_started) {
        /* FR_ALLOW_CAMERA_ONLY: capture and display only. */
    } else if (s->sweep_hz) {
        uint64_t now = now_ns();
        if (s->sweep_period_ns && now >= s->next_infer_ns) {
            if (fr_sweep_advance(&s->next_infer_ns, now, s->sweep_period_ns))
                return -1;
            face_e2e_submit_artvg(p, i);
        }
    } else if (s->infer_1fps) {
        /* Detection and recognition keep the last result between submissions. */
        if (now_ns() >= s->next_infer_ns) {
            s->next_infer_ns = now_ns() + 1000000000ULL;
            fr_submit(s, p, i);
        }
    } else if (!(s->submit_10fps && i % 5U >= 2U)) {
        fr_submit(s, p, i);
    }
    effect->submit_ns = now_ns() - begin;
    effect->submit_sample = 1;

    begin = now_ns();
    if (fr.face_started && !s->bench && !effect->skip_display)
        face_e2e_overlay(p);
    effect->overlay_ns = now_ns() - begin;
    effect->overlay_sample = 1;
    if (fr_failed())
        return -1;

    if (i == FR_REVIEW_INDEX && s->review_path) {
        struct vt_sink review = VT_SINK_INIT;
        int rc = vt_sink_open(&review, s->review_path, &s->source);
        if (!rc)
            rc = fr_frame_io(p, NULL, &review);
        if (vt_sink_close(&review))
            rc = -1;
        if (rc)
            return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static const struct video_app_config config = {
        .name = "FR",
        .submit_metric = "face_submit",
        .overlay_metric = "face_overlay",
        .start = fr_start,
        .capture_begin = fr_capture_begin,
        .capture_end = fr_capture_end,
        .process = fr_process,
        .detailed_metrics = 1,
        .handle_sighup = 1,
        .failed = fr_failed,
        .stop = fr_stop,
    };
    int rc = video_app_run(argc, argv, &config);

    return rc ? rc : (fr_failed() ? -1 : 0);
}
