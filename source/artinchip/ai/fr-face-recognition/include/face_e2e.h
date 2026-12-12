// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_E2E_H
#define FACE_E2E_H

#include <stddef.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "face_e2e_core.h"
#include "face_gallery.h"
#include "face_track.h"

#define FR_E2E_MAX_FACES FR_TRACK_MAX
#define FR_E2E_FRAME_SLOTS 3U

enum fr_e2e_slot_state {
    FR_E2E_SLOT_FREE = 0,
    FR_E2E_SLOT_FILLING,
    FR_E2E_SLOT_PENDING,
    FR_E2E_SLOT_CONSUMING,
};

enum fr_e2e_lifecycle_state {
    FR_E2E_STOPPED = 0,
    FR_E2E_STARTING,
    FR_E2E_RUNNING,
    FR_E2E_STOPPING,
};

struct fr_e2e_frame_queue {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    enum fr_e2e_slot_state state[FR_E2E_FRAME_SLOTS];
    uint32_t sequence[FR_E2E_FRAME_SLOTS];
    int pending_slot;
    uint64_t dropped_frames;
};

struct fr_e2e_lifecycle {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    enum fr_e2e_lifecycle_state state;
    unsigned submit_inflight;
    unsigned overlay_inflight;
    atomic_bool running;
};

struct fr_render_fps {
    uint64_t window_start_ns;
    uint32_t frames;
    float value;
};

struct video_plane;

struct fr_e2e_snapshot {
    uint32_t sequence;
    size_t count;
    struct fr_track tracks[FR_E2E_MAX_FACES];
};

struct fr_e2e_engine {
    struct fr_track_manager tracker;
    uint32_t gallery_generation;
    int source_width;
    int source_height;
    struct fr_e2e_snapshot snapshot;
};

typedef int (*fr_e2e_recognize_fn)(void *context,
                                   const struct fr_face *face,
                                   uint32_t track_id,
                                   float embedding[FR_EMBEDDING_SIZE]);

void fr_e2e_engine_init(struct fr_e2e_engine *engine,
                        const struct fr_track_manager *initial_tracker,
                        int source_width, int source_height);
int fr_e2e_engine_process(struct fr_e2e_engine *engine,
                          const struct fr_gallery *gallery_snapshot,
                          const struct fr_face *model_faces,
                          size_t face_count, uint64_t now_ms,
                          fr_e2e_recognize_fn recognize, void *context);
int fr_e2e_engine_detect(struct fr_e2e_engine *engine,
                         const struct fr_gallery *gallery_snapshot,
                         const struct fr_face *model_faces, size_t face_count,
                         uint64_t now_ms, struct fr_track *candidate);
int fr_e2e_engine_apply_identity(struct fr_e2e_engine *engine,
                                 const struct fr_gallery *gallery_snapshot,
                                 uint32_t track_id, uint32_t generation,
                                 const float embedding[FR_EMBEDDING_SIZE]);
int fr_e2e_engine_snapshot(const struct fr_e2e_engine *engine,
                           struct fr_e2e_snapshot *snapshot);

int fr_e2e_dma_attempts_for_starts(const int start_results[2]);
void fr_render_fps_init(struct fr_render_fps *fps, uint64_t now_ns);
float fr_render_fps_update(struct fr_render_fps *fps, uint64_t now_ns);
int fr_e2e_frame_queue_init(struct fr_e2e_frame_queue *queue);
void fr_e2e_frame_queue_destroy(struct fr_e2e_frame_queue *queue);
int fr_e2e_frame_claim_fill(struct fr_e2e_frame_queue *queue);
void fr_e2e_frame_abort_fill(struct fr_e2e_frame_queue *queue, int slot);
void fr_e2e_frame_publish(struct fr_e2e_frame_queue *queue, int slot,
                          uint32_t sequence);
int fr_e2e_frame_claim_consume(struct fr_e2e_frame_queue *queue,
                               uint32_t *sequence);
void fr_e2e_frame_release_consume(struct fr_e2e_frame_queue *queue, int slot);
int fr_e2e_frame_busy(struct fr_e2e_frame_queue *queue);
int fr_e2e_lifecycle_init(struct fr_e2e_lifecycle *lifecycle);
void fr_e2e_lifecycle_destroy(struct fr_e2e_lifecycle *lifecycle);
int fr_e2e_mark_failed(atomic_bool *failed,
                       struct fr_e2e_lifecycle *lifecycle);
int fr_e2e_callback_enter(struct fr_e2e_lifecycle *lifecycle, int overlay);
void fr_e2e_callback_leave(struct fr_e2e_lifecycle *lifecycle, int overlay);

int face_e2e_start(int width, int height);
int face_e2e_stop(void);
int face_e2e_failed(void);
void face_e2e_submit(struct video_plane *planes, uint32_t sequence);
void face_e2e_submit_artvg(struct video_plane *planes, uint32_t sequence);
void face_e2e_overlay(struct video_plane *planes);

#endif
