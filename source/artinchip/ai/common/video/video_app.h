// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef VIDEO_APP_H
#define VIDEO_APP_H
#include <stdint.h>
struct video_plane;
struct v4l2_format;
/* One application invocation per process; configuration has static lifetime.
 * The module owns camera/display threads, not the model's inference scheduler.
 * process borrows planes until return: async consumers must copy or otherwise
 * finish their ownership transfer before return. stop drains model callbacks.
 * SIGINT/SIGTERM only record a lock-free stop request; capture polls at 50ms.
 * start/stop run only for VIN 0, never for -o file capture.
 * process defaults to that same scope unless process_all_frames is enabled.
 * failed is also queried by other VIN capture waits (except -o).
 * stop must establish its stopping state BEFORE cancelling backend inference,
 * join/drain, and preserve sticky failures published before that boundary.
 * failed is queried before and after stop, even when a signal requested exit.
 * Option/format validation is independent of model start and file capture.
 * No backend, live_runtime, worker protocol or model-private types here.
 */
/* capture_begin/end run per VIN, including -o. end is called exactly once
 * after begin, even on begin failure; state is owned by that capture thread.
 * process_all_frames opts into other VINs and -o; default remains VIN0/display.
 * Effects apply only to the current borrowed frame. File output wins over skip.
 * detailed_metrics opts into callback-provided submit/overlay samples. */
struct video_capture_info {
    int dev_id, width, height, out_to_file;
    uint32_t frame_limit;
};
struct video_frame_effect {
    int skip_display, submit_sample, overlay_sample;
    uint64_t submit_ns, overlay_ns;
};
struct video_app_config {
    const char *name;
    const char *submit_metric;
    const char *overlay_metric;
    /* Optional: adapters without additional restrictions retain the VIN CLI. */
    int (*validate_options)(const char *sensor, const char *format,
                            unsigned width, unsigned height, int rotation);
    int (*validate_format)(const struct v4l2_format *format);
    int (*start)(int width, int height);
    int (*capture_begin)(const struct video_capture_info *info, void **state);
    void (*capture_end)(void *state, int capture_rc);
    int (*process)(void *state, const struct video_capture_info *info,
                   struct video_plane *planes, uint32_t sequence,
                   struct video_frame_effect *effect);
    int process_all_frames, detailed_metrics, handle_sighup;
    int (*failed)(void);
    void (*stop)(void);

};
int video_app_run(int argc, char **argv, const struct video_app_config *config);
#endif
