// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_recognition_queue.h"

#include <string.h>

int fr_recognition_queue_init(struct fr_recognition_queue *queue)
{
    if (!queue)
        return -1;
    memset(queue, 0, sizeof(*queue));
    if (pthread_mutex_init(&queue->mutex, NULL) != 0)
        return -1;
    if (pthread_cond_init(&queue->cond, NULL) != 0) {
        pthread_mutex_destroy(&queue->mutex);
        return -1;
    }
    return 0;
}

void fr_recognition_queue_destroy(struct fr_recognition_queue *queue)
{
    if (!queue)
        return;
    pthread_cond_destroy(&queue->cond);
    pthread_mutex_destroy(&queue->mutex);
}

struct fr_recognition_submit_result fr_recognition_queue_submit_latest(
    struct fr_recognition_queue *queue, const struct fr_recognition_job *job)
{
    size_t index;
    struct fr_recognition_submit_result result;

    memset(&result, 0, sizeof(result));
    if (!queue || !job || job->track_id == 0U || job->track_generation == 0U)
        return result;
    pthread_mutex_lock(&queue->mutex);
    if (queue->stopped)
        goto done;
    if (queue->inflight_track_id == job->track_id &&
        queue->inflight_generation == job->track_generation)
        goto done;
    for (index = 0U; index < queue->count; ++index) {
        if (queue->pending[index].track_id == job->track_id &&
            queue->pending[index].track_generation == job->track_generation) {
            queue->pending[index] = *job;
            result.accepted = 1;
            goto signal;
        }
    }
    if (queue->count == FR_RECOGNITION_QUEUE_CAPACITY) {
        result.evicted = 1;
        result.evicted_track_id = queue->pending[0].track_id;
        result.evicted_generation = queue->pending[0].track_generation;
        memmove(&queue->pending[0], &queue->pending[1],
                (queue->count - 1U) * sizeof(queue->pending[0]));
        --queue->count;
        ++queue->dropped;
    }
    queue->pending[queue->count++] = *job;
    result.accepted = 1;
signal:
    pthread_cond_signal(&queue->cond);
done:
    pthread_mutex_unlock(&queue->mutex);
    return result;
}

int fr_recognition_queue_submit(struct fr_recognition_queue *queue,
                                const struct fr_recognition_job *job)
{
    return fr_recognition_queue_submit_latest(queue, job).accepted;
}

int fr_recognition_queue_claim(struct fr_recognition_queue *queue,
                               struct fr_recognition_job *job)
{
    if (!queue || !job)
        return -1;
    pthread_mutex_lock(&queue->mutex);
    while (!queue->stopped && queue->count == 0U)
        pthread_cond_wait(&queue->cond, &queue->mutex);
    if (queue->stopped) {
        pthread_mutex_unlock(&queue->mutex);
        return 0;
    }
    *job = queue->pending[0];
    memmove(&queue->pending[0], &queue->pending[1],
            (queue->count - 1U) * sizeof(queue->pending[0]));
    --queue->count;
    queue->inflight_track_id = job->track_id;
    queue->inflight_generation = job->track_generation;
    pthread_mutex_unlock(&queue->mutex);
    return 1;
}

void fr_recognition_queue_complete(struct fr_recognition_queue *queue,
                                   uint32_t track_id, uint32_t generation)
{
    if (!queue)
        return;
    pthread_mutex_lock(&queue->mutex);
    if (queue->inflight_track_id == track_id &&
        queue->inflight_generation == generation) {
        queue->inflight_track_id = 0U;
        queue->inflight_generation = 0U;
    }
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

void fr_recognition_queue_cancel(struct fr_recognition_queue *queue,
                                 uint32_t track_id, uint32_t generation)
{
    size_t index;

    if (!queue)
        return;
    pthread_mutex_lock(&queue->mutex);
    if (queue->inflight_track_id == track_id &&
        queue->inflight_generation == generation) {
        queue->inflight_track_id = 0U;
        queue->inflight_generation = 0U;
    }
    for (index = 0U; index < queue->count;) {
        if (queue->pending[index].track_id == track_id &&
            queue->pending[index].track_generation == generation) {
            memmove(&queue->pending[index], &queue->pending[index + 1U],
                    (queue->count - index - 1U) * sizeof(queue->pending[0]));
            --queue->count;
        } else {
            ++index;
        }
    }
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

void fr_recognition_queue_stop(struct fr_recognition_queue *queue)
{
    if (!queue)
        return;
    pthread_mutex_lock(&queue->mutex);
    queue->stopped = 1;
    queue->count = 0U;
    queue->inflight_track_id = 0U;
    queue->inflight_generation = 0U;
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

size_t fr_recognition_queue_count(struct fr_recognition_queue *queue)
{
    size_t count;

    pthread_mutex_lock(&queue->mutex);
    count = queue->count;
    pthread_mutex_unlock(&queue->mutex);
    return count;
}

uint64_t fr_recognition_queue_dropped(struct fr_recognition_queue *queue)
{
    uint64_t dropped;

    pthread_mutex_lock(&queue->mutex);
    dropped = queue->dropped;
    pthread_mutex_unlock(&queue->mutex);
    return dropped;
}
