// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_CONTROL_H
#define FACE_CONTROL_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "face_gallery.h"
#include "face_storage.h"

#define FR_CONTROL_SOCKET "/tmp/fr-face-recognition/control.sock"
#define FR_CONTROL_LINE_MAX 256U
#define FR_ENROLL_MAX_SAMPLES 5U
#define FR_ENROLL_INTERVAL_MS 500U
#define FR_ENROLL_TIMEOUT_MS 60000U

enum fr_enroll_phase {
    FR_ENROLL_IDLE = 0,
    FR_ENROLL_COLLECTING,
    FR_ENROLL_COMMITTING
};

struct fr_enroll_state {
    enum fr_enroll_phase phase;
    uint64_t epoch;
    uint32_t base_generation;
    uint32_t person_id;
    char alias[FR_GALLERY_ALIAS_MAX + 1U];
    size_t target_samples;
    size_t accepted;
    uint64_t started_ms;
    uint64_t last_sample_ms;
    char reason[32];
    float samples[FR_ENROLL_MAX_SAMPLES][FR_GALLERY_EMBEDDING_SIZE];
};

typedef int (*fr_control_save_fn)(const struct fr_gallery *gallery,
                                  const char *path, void *opaque);
typedef int (*fr_control_photo_import_fn)(void *opaque,
    size_t frame_index, float embedding[FR_GALLERY_EMBEDDING_SIZE], char reason[32]);

struct fr_control {
    struct fr_gallery *gallery;
    const char *gallery_path;
    struct fr_storage *storage; /* Owned by caller, outlives control. */
    pthread_mutex_t gallery_publish_mutex;
    pthread_mutex_t gallery_writer_mutex;
    pthread_mutex_t enroll_mutex;
    struct fr_enroll_state enroll;
    fr_control_save_fn save_fn;
    void *save_opaque;
    fr_control_photo_import_fn photo_import_fn;
    void *photo_import_opaque;
    int initialized;
};

/* Initialize only fresh/destroyed storage, with no concurrent users.
 * Return 0 on success, -1 after unwinding any partially initialized locks. */
int fr_control_init(struct fr_control *control, struct fr_gallery *gallery,
                    const char *gallery_path);
int fr_control_init_storage(struct fr_control *, struct fr_gallery *, struct fr_storage *);
void fr_control_destroy(struct fr_control *control);
int fr_control_gallery_snapshot(struct fr_control *control,
                                struct fr_gallery *snapshot);
int fr_control_enroll_is_active(struct fr_control *control);
int fr_control_command(struct fr_control *control, const char *line,
                       char *response, size_t response_size);
/* frontal: result of fr_face_is_frontal() for the observed face. */
int fr_control_enroll_observe(struct fr_control *control, const float *embedding,
                              size_t face_count, float score, float width, float height,
                              int frontal, float sharpness, uint64_t now_ms);
/* Feedback for frames that never reach recognition (for example NO_FACE when
 * nothing is detected). Also applies the enrolment timeout, so an enrolment
 * with nobody in view still ends with TIMEOUT. Returns 0 while collecting. */
int fr_control_enroll_reject(struct fr_control *control, const char *reason,
                             uint64_t now_ms);
int fr_control_serve(struct fr_control *control, const char *socket_path,
                     atomic_bool *running);

/* Host-test seam: install only while no writer transaction is active. */
void fr_control_test_set_save_hook(struct fr_control *control,
                                   fr_control_save_fn save_fn, void *opaque);
void fr_control_set_photo_import_hook(struct fr_control *control,
    fr_control_photo_import_fn import_fn, void *opaque);

#endif
