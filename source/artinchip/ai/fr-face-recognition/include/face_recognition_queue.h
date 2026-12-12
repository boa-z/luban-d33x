// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_RECOGNITION_QUEUE_H
#define FACE_RECOGNITION_QUEUE_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "face_e2e_core.h"
#define FR_RECOGNITION_QUEUE_CAPACITY 4U

struct fr_recognition_job {
    uint32_t track_id;
    uint32_t track_generation;
    uint32_t frame_sequence;
    uint32_t face_count;
    struct fr_face face;
    float sharpness;
    float input[3U * FR_SFACE_SIZE * FR_SFACE_SIZE];
};

struct fr_recognition_submit_result {
    int accepted;
    int evicted;
    uint32_t evicted_track_id;
    uint32_t evicted_generation;
};

struct fr_recognition_queue {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    struct fr_recognition_job pending[FR_RECOGNITION_QUEUE_CAPACITY];
    size_t count;
    uint64_t dropped;
    uint32_t inflight_track_id;
    uint32_t inflight_generation;
    int stopped;
};

int fr_recognition_queue_init(struct fr_recognition_queue *queue);
void fr_recognition_queue_destroy(struct fr_recognition_queue *queue);
int fr_recognition_queue_submit(struct fr_recognition_queue *queue,
                                const struct fr_recognition_job *job);
struct fr_recognition_submit_result fr_recognition_queue_submit_latest(
    struct fr_recognition_queue *queue, const struct fr_recognition_job *job);
int fr_recognition_queue_claim(struct fr_recognition_queue *queue,
                               struct fr_recognition_job *job);
void fr_recognition_queue_complete(struct fr_recognition_queue *queue,
                                   uint32_t track_id, uint32_t generation);
void fr_recognition_queue_cancel(struct fr_recognition_queue *queue,
                                 uint32_t track_id, uint32_t generation);
void fr_recognition_queue_stop(struct fr_recognition_queue *queue);
size_t fr_recognition_queue_count(struct fr_recognition_queue *queue);
uint64_t fr_recognition_queue_dropped(struct fr_recognition_queue *queue);

#endif
