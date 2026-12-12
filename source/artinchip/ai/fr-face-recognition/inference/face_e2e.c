// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _POSIX_C_SOURCE 200809L
#include "face_e2e.h"
#include "fr_string.h"

#include <string.h>

#define FR_FPS_WINDOW_NS 1000000000ULL

void fr_render_fps_init(struct fr_render_fps *fps, uint64_t now_ns)
{
    if (!fps)
        return;
    memset(fps, 0, sizeof(*fps));
    fps->window_start_ns = now_ns;
}

float fr_render_fps_update(struct fr_render_fps *fps, uint64_t now_ns)
{
    uint64_t elapsed;

    if (!fps)
        return 0.0f;
    ++fps->frames;
    elapsed = now_ns - fps->window_start_ns;
    if (elapsed >= FR_FPS_WINDOW_NS) {
        fps->value = (float)((double)fps->frames * 1000000000.0 /
                             (double)elapsed);
        fps->frames = 0U;
        fps->window_start_ns = now_ns;
    }
    return fps->value;
}

static void clear_track_identities(struct fr_track_manager *manager)
{
    size_t index;

    for (index = 0; index < manager->count; ++index) {
        fr_identity_filter_init(&manager->tracks[index].identity);
        memset(&manager->tracks[index].decision, 0,
               sizeof(manager->tracks[index].decision));
    }
}

void fr_e2e_engine_init(struct fr_e2e_engine *engine,
                        const struct fr_track_manager *initial_tracker,
                        int source_width, int source_height)
{
    if (!engine)
        return;
    memset(engine, 0, sizeof(*engine));
    if (initial_tracker)
        engine->tracker = *initial_tracker;
    else
        fr_track_manager_init(&engine->tracker);
    engine->gallery_generation = 0U;
    engine->source_width = source_width;
    engine->source_height = source_height;
}

int fr_e2e_engine_detect(struct fr_e2e_engine *engine,
                         const struct fr_gallery *gallery_snapshot,
                         const struct fr_face *model_faces, size_t face_count,
                         uint64_t now_ms, struct fr_track *candidate)
{
    struct fr_face source_faces[FR_E2E_MAX_FACES];
    struct fr_track *due;
    size_t count;
    size_t index;

    if (!engine || (!model_faces && face_count != 0U))
        return -1;
    count = face_count < FR_E2E_MAX_FACES ? face_count : FR_E2E_MAX_FACES;
    for (index = 0; index < count; ++index) {
        source_faces[index] = model_faces[index];
        fr_yunet_face_to_source(&source_faces[index], engine->source_width,
                                engine->source_height);
    }
    if (fr_track_update(&engine->tracker, source_faces, count, now_ms) < 0)
        return -1;
    for (index = 0; index < engine->tracker.count; ++index) {
        if (!engine->tracker.tracks[index].matched &&
            engine->tracker.tracks[index].miss_count > 0U) {
            fr_identity_filter_init(&engine->tracker.tracks[index].identity);
            memset(&engine->tracker.tracks[index].decision, 0,
                   sizeof(engine->tracker.tracks[index].decision));
        }
    }
    if (gallery_snapshot &&
        engine->gallery_generation != gallery_snapshot->generation) {
        clear_track_identities(&engine->tracker);
        engine->gallery_generation = gallery_snapshot->generation;
    }
    due = fr_track_select_recognition(&engine->tracker);
    if (candidate)
        memset(candidate, 0, sizeof(*candidate));
    if (due && candidate)
        *candidate = *due;
    else if (due)
        fr_track_finish_recognition(&engine->tracker, due->track_id,
                                    due->generation);
    memset(&engine->snapshot, 0, sizeof(engine->snapshot));
    engine->snapshot.count = engine->tracker.count;
    for (index = 0; index < engine->tracker.count; ++index)
        engine->snapshot.tracks[index] = engine->tracker.tracks[index];
    return (int)engine->tracker.count;
}

int fr_e2e_engine_apply_identity(struct fr_e2e_engine *engine,
                                 const struct fr_gallery *gallery_snapshot,
                                 uint32_t track_id, uint32_t generation,
                                 const float embedding[FR_EMBEDDING_SIZE])
{
    struct fr_identity_decision raw;

    if (!engine || !gallery_snapshot || !embedding)
        return -1;
    if (fr_identity_decide(gallery_snapshot, embedding,
                           FR_IDENTITY_THRESHOLD, FR_IDENTITY_MARGIN,
                           &raw) < 0) {
        fr_track_finish_recognition(&engine->tracker, track_id, generation);
        return -1;
    }
    return fr_track_apply_identity(&engine->tracker, track_id, generation,
                                   &raw, gallery_snapshot);
}

int fr_e2e_engine_process(struct fr_e2e_engine *engine,
                          const struct fr_gallery *gallery_snapshot,
                          const struct fr_face *model_faces,
                          size_t face_count, uint64_t now_ms,
                          fr_e2e_recognize_fn recognize, void *context)
{
    struct fr_track candidate;
    int result = fr_e2e_engine_detect(engine, gallery_snapshot, model_faces,
                                      face_count, now_ms, &candidate);

    if (result < 0)
        return result;
    if (candidate.track_id != 0U && recognize) {
        float embedding[FR_EMBEDDING_SIZE];
        if (recognize(context, &candidate.face, candidate.track_id,
                      embedding) == 0) {
            if (gallery_snapshot)
                (void)fr_e2e_engine_apply_identity(engine, gallery_snapshot,
                                                   candidate.track_id,
                                                   candidate.generation,
                                                   embedding);
            else
                fr_track_finish_recognition(&engine->tracker,
                                            candidate.track_id,
                                            candidate.generation);
        } else {
            fr_track_finish_recognition(&engine->tracker, candidate.track_id,
                                        candidate.generation);
        }
    } else if (candidate.track_id != 0U) {
        fr_track_finish_recognition(&engine->tracker, candidate.track_id,
                                    candidate.generation);
    }
    memset(&engine->snapshot, 0, sizeof(engine->snapshot));
    engine->snapshot.count = engine->tracker.count;
    for (size_t index = 0; index < engine->tracker.count; ++index)
        engine->snapshot.tracks[index] = engine->tracker.tracks[index];
    return result;
}

int fr_e2e_engine_snapshot(const struct fr_e2e_engine *engine,
                           struct fr_e2e_snapshot *snapshot)
{
    if (!engine || !snapshot)
        return -1;
    *snapshot = engine->snapshot;
    return 0;
}


int fr_e2e_dma_attempts_for_starts(const int start_results[2])
{
    if (!start_results)
        return 0;
    return start_results[0] < 0 ? 1 : 2;
}

int fr_e2e_frame_queue_init(struct fr_e2e_frame_queue *queue)
{
    if (!queue)
        return -1;
    memset(queue, 0, sizeof(*queue));
    queue->pending_slot = -1;
    if (pthread_mutex_init(&queue->mutex, NULL) != 0)
        return -1;
    if (pthread_cond_init(&queue->cond, NULL) != 0) {
        pthread_mutex_destroy(&queue->mutex);
        return -1;
    }
    return 0;
}

void fr_e2e_frame_queue_destroy(struct fr_e2e_frame_queue *queue)
{
    if (!queue)
        return;
    pthread_cond_destroy(&queue->cond);
    pthread_mutex_destroy(&queue->mutex);
}

int fr_e2e_frame_claim_fill(struct fr_e2e_frame_queue *queue)
{
    size_t index;
    int slot = -1;

    pthread_mutex_lock(&queue->mutex);
    for (index = 0; index < FR_E2E_FRAME_SLOTS; ++index) {
        if (queue->state[index] == FR_E2E_SLOT_FREE) {
            queue->state[index] = FR_E2E_SLOT_FILLING;
            slot = (int)index;
            break;
        }
    }
    pthread_mutex_unlock(&queue->mutex);
    return slot;
}

void fr_e2e_frame_abort_fill(struct fr_e2e_frame_queue *queue, int slot)
{
    pthread_mutex_lock(&queue->mutex);
    if (slot >= 0 && slot < (int)FR_E2E_FRAME_SLOTS &&
        queue->state[slot] == FR_E2E_SLOT_FILLING)
        queue->state[slot] = FR_E2E_SLOT_FREE;
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

void fr_e2e_frame_publish(struct fr_e2e_frame_queue *queue, int slot,
                          uint32_t sequence)
{
    pthread_mutex_lock(&queue->mutex);
    if (slot >= 0 && slot < (int)FR_E2E_FRAME_SLOTS &&
        queue->state[slot] == FR_E2E_SLOT_FILLING) {
        if (queue->pending_slot >= 0) {
            queue->state[queue->pending_slot] = FR_E2E_SLOT_FREE;
            ++queue->dropped_frames;
        }
        queue->state[slot] = FR_E2E_SLOT_PENDING;
        queue->sequence[slot] = sequence;
        queue->pending_slot = slot;
        pthread_cond_signal(&queue->cond);
    }
    pthread_mutex_unlock(&queue->mutex);
}

int fr_e2e_frame_claim_consume(struct fr_e2e_frame_queue *queue,
                               uint32_t *sequence)
{
    int slot;

    pthread_mutex_lock(&queue->mutex);
    slot = queue->pending_slot;
    if (slot >= 0) {
        queue->pending_slot = -1;
        queue->state[slot] = FR_E2E_SLOT_CONSUMING;
        if (sequence)
            *sequence = queue->sequence[slot];
    }
    pthread_mutex_unlock(&queue->mutex);
    return slot;
}

void fr_e2e_frame_release_consume(struct fr_e2e_frame_queue *queue, int slot)
{
    pthread_mutex_lock(&queue->mutex);
    if (slot >= 0 && slot < (int)FR_E2E_FRAME_SLOTS &&
        queue->state[slot] == FR_E2E_SLOT_CONSUMING)
        queue->state[slot] = FR_E2E_SLOT_FREE;
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

int fr_e2e_frame_busy(struct fr_e2e_frame_queue *queue)
{
    size_t index;
    int busy = 0;

    pthread_mutex_lock(&queue->mutex);
    for (index = 0; index < FR_E2E_FRAME_SLOTS; ++index) {
        if (queue->state[index] == FR_E2E_SLOT_FILLING ||
            queue->state[index] == FR_E2E_SLOT_CONSUMING) {
            busy = 1;
            break;
        }
    }
    pthread_mutex_unlock(&queue->mutex);
    return busy;
}

int fr_e2e_lifecycle_init(struct fr_e2e_lifecycle *lifecycle)
{
    if (!lifecycle)
        return -1;
    memset(lifecycle, 0, sizeof(*lifecycle));
    atomic_init(&lifecycle->running, 0);
    if (pthread_mutex_init(&lifecycle->mutex, NULL) != 0)
        return -1;
    if (pthread_cond_init(&lifecycle->cond, NULL) != 0) {
        pthread_mutex_destroy(&lifecycle->mutex);
        return -1;
    }
    return 0;
}

void fr_e2e_lifecycle_destroy(struct fr_e2e_lifecycle *lifecycle)
{
    if (!lifecycle)
        return;
    pthread_cond_destroy(&lifecycle->cond);
    pthread_mutex_destroy(&lifecycle->mutex);
}

int fr_e2e_mark_failed(atomic_bool *failed,
                       struct fr_e2e_lifecycle *lifecycle)
{
    int first;

    if (!failed || !lifecycle)
        return 0;
    first = !atomic_exchange(failed, 1);
    atomic_store(&lifecycle->running, 0);
    return first;
}

int fr_e2e_callback_enter(struct fr_e2e_lifecycle *lifecycle, int overlay)
{
    int accepted = 0;

    pthread_mutex_lock(&lifecycle->mutex);
    if (lifecycle->state == FR_E2E_RUNNING) {
        if (overlay)
            ++lifecycle->overlay_inflight;
        else
            ++lifecycle->submit_inflight;
        accepted = 1;
    }
    pthread_mutex_unlock(&lifecycle->mutex);
    return accepted;
}

void fr_e2e_callback_leave(struct fr_e2e_lifecycle *lifecycle, int overlay)
{
    pthread_mutex_lock(&lifecycle->mutex);
    if (overlay) {
        if (lifecycle->overlay_inflight > 0U)
            --lifecycle->overlay_inflight;
    } else if (lifecycle->submit_inflight > 0U) {
        --lifecycle->submit_inflight;
    }
    pthread_cond_broadcast(&lifecycle->cond);
    pthread_mutex_unlock(&lifecycle->mutex);
}

#ifndef FR_E2E_HOST_TEST
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/v4l2-subdev.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "face_artvg.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <artinchip/sample_base.h>
#pragma GCC diagnostic pop

#include "face_control.h"
#include "face_osd.h"
#include "face_recognition_queue.h"
#include "persistent_client.h"
#include <sys/socket.h>
#include "video_plane.h"
#include "ai_debug.h"

#ifndef FR_ASSET_ROOT
#define FR_ASSET_ROOT "/usr/local/share/fr-face-recognition"
#endif
#define FR_WORK_ROOT "/tmp/fr-face-recognition"
#ifndef FR_STATE_ROOT
#define FR_STATE_ROOT "/var/lib/fr-face-recognition"
#endif
#define FR_YUNET_WORK FR_WORK_ROOT "/yunet-work"
#define FR_SFACE_WORK FR_WORK_ROOT "/sface-work"
#define FR_GALLERY_PATH FR_STATE_ROOT "/gallery.bin"
#define FR_YUNET_RUNTIME FR_ASSET_ROOT "/yunet_worker"
#define FR_YUNET_MODEL FR_ASSET_ROOT "/yunet.bm"
#define FR_SFACE_RUNTIME FR_ASSET_ROOT "/sface_worker"
#define FR_SFACE_MODEL FR_ASSET_ROOT "/sface.bm"

#define FR_PHOTO_INPUT FR_WORK_ROOT "/photo-import.rgb"
#define FR_PHOTO_BYTES (FR_YUNET_SIZE * FR_YUNET_SIZE * 3U)
#define FR_PHOTO_BATCH_BYTES (FR_ENROLL_MAX_SAMPLES * FR_PHOTO_BYTES)
#define FR_RUNTIME_TIMEOUT_MS 5000U

/* Frozen 320x320 worker output lengths in bytes, not float element counts.
 * The first tensor is 40x40 float32: 1600 elements, 6400 bytes. */
static const size_t yunet_output_bytes[FR_YUNET_OUTPUTS] = {
    6400U, 1600U, 400U, 6400U, 1600U, 400U,
    25600U, 6400U, 1600U, 64000U, 16000U, 4000U,
};

struct fr_metric {
    uint64_t count;
    uint64_t skips;
    double sum_ms;
    double max_ms;
};

struct fr_stage_metrics {
    struct fr_metric yunet_preprocess;
    struct fr_metric yunet_input_write;
    struct fr_metric yunet_runtime;
    struct fr_metric yunet_graph;
    struct fr_metric yunet_output_read;
    struct fr_metric yunet_decode;
    struct fr_metric sface_align;
    struct fr_metric sface_input_write;
    struct fr_metric sface_runtime;
    struct fr_metric sface_graph;
    struct fr_metric sface_output_read;
    struct fr_metric gallery_track;
    struct fr_metric overlay_snapshot;
    struct fr_metric overlay_dma_begin;
    struct fr_metric overlay_osd;
    struct fr_metric overlay_dma_end;
};

enum fr_init_stage {
    FR_INIT_EMPTY, FR_INIT_BUFFERS, FR_INIT_ARTVG, FR_INIT_ARTVG_MUTEX,
    FR_INIT_CONTROL, FR_INIT_FRAMES, FR_INIT_RECOGNITION, FR_INIT_LIFECYCLE,
    FR_INIT_RESULT_MUTEX, FR_INIT_METRIC_MUTEX, FR_INIT_ENGINE_MUTEX,
    FR_INIT_YUNET_MUTEX, FR_INIT_SFACE_MUTEX, FR_INIT_WORKERS
};

struct fr_state {
    enum fr_init_stage init_stage;
    int cpu_preprocess;
    int detector_only_bench;
    unsigned int detector_only_count;
    pthread_t inference_thread;
    pthread_t recognition_thread;
    pthread_t control_thread;
    struct fr_e2e_frame_queue frames;
    struct fr_recognition_queue recognition;
    struct fr_e2e_lifecycle lifecycle;
    pthread_mutex_t result_mutex;
    pthread_mutex_t metric_mutex;
    pthread_mutex_t engine_mutex;
    pthread_mutex_t yunet_mutex;
    pthread_mutex_t sface_mutex;
    struct pw_client yunet_worker;
    struct pw_client sface_worker;
    uint8_t *slot_y[FR_E2E_FRAME_SLOTS];
    uint8_t *slot_uv[FR_E2E_FRAME_SLOTS];
    float *slot_yunet[FR_E2E_FRAME_SLOTS];
    pthread_mutex_t artvg_mutex;
    float *yunet_input;
    float *sface_input;
    float *yunet_outputs[FR_YUNET_OUTPUTS];
    struct fr_gallery gallery;
    struct fr_control control;
    struct fr_e2e_engine engine;
    struct fr_e2e_snapshot result;
    struct fr_metric submit_metric;
    struct fr_metric overlay_metric;
    struct fr_stage_metrics stage;
    struct fr_render_fps render_fps;
    int width;
    int height;
    int control_started;
    int recognition_started;
    int yunet_runtime_active;
    int sface_runtime_active;
    uint64_t runtime_overlap_count;
    atomic_bool failed;
};

struct recognize_context {
    size_t face_count;
    uint64_t now_ms;
};

static struct fr_state g_face;
static struct fr_storage g_storage = { .root_fd = -1, .dir_fd = -1 };
static pthread_mutex_t g_api_mutex = PTHREAD_MUTEX_INITIALIZER;
static enum fr_e2e_lifecycle_state g_api_state = FR_E2E_STOPPED;

static void runtime_failed(const char *worker, uint64_t request_id,
                           int error_number)
{
    int running;

    pthread_mutex_lock(&g_face.lifecycle.mutex);
    running = g_face.lifecycle.state == FR_E2E_RUNNING;
    pthread_mutex_unlock(&g_face.lifecycle.mutex);
    if (!running)
        return;
    if (fr_e2e_mark_failed(&g_face.failed, &g_face.lifecycle))
        printf("[FACE] fatal worker=%s request=%llu errno=%d\n", worker,
               (unsigned long long)request_id, error_number);
    pthread_mutex_lock(&g_face.frames.mutex);
    pthread_cond_broadcast(&g_face.frames.cond);
    pthread_mutex_unlock(&g_face.frames.mutex);
    fr_recognition_queue_stop(&g_face.recognition);
    /* The camera loop polls face_e2e_failed() and stops capture. */
}


static uint64_t monotonic_ns(void)
{
    struct timespec value;

    clock_gettime(CLOCK_MONOTONIC, &value);
    return (uint64_t)value.tv_sec * 1000000000ULL + (uint64_t)value.tv_nsec;
}

static uint64_t monotonic_ms(void)
{
    return monotonic_ns() / 1000000ULL;
}

static double elapsed_ms(uint64_t start, uint64_t end)
{
    return (double)(end - start) / 1000000.0;
}

static void metric_add(struct fr_metric *metric, double milliseconds)
{
    pthread_mutex_lock(&g_face.metric_mutex);
    ++metric->count;
    metric->sum_ms += milliseconds;
    if (milliseconds > metric->max_ms)
        metric->max_ms = milliseconds;
    pthread_mutex_unlock(&g_face.metric_mutex);
}

static void metric_skip(struct fr_metric *metric)
{
    pthread_mutex_lock(&g_face.metric_mutex);
    ++metric->skips;
    pthread_mutex_unlock(&g_face.metric_mutex);
}

static void print_metric(const char *name, const struct fr_metric *metric)
{
    double average = metric->count ? metric->sum_ms / (double)metric->count : 0.0;

    printf("[FACE_TIMING] stage=%s count=%llu skips=%llu avg_ms=%.3f "
           "max_ms=%.3f\n", name, (unsigned long long)metric->count,
           (unsigned long long)metric->skips, average, metric->max_ms);
}

static int callback_enter(int overlay)
{
    int accepted = 0;

    pthread_mutex_lock(&g_api_mutex);
    if (g_api_state == FR_E2E_RUNNING)
        accepted = fr_e2e_callback_enter(&g_face.lifecycle, overlay);
    pthread_mutex_unlock(&g_api_mutex);
    return accepted;
}

static void callback_leave(int overlay)
{
    fr_e2e_callback_leave(&g_face.lifecycle, overlay);
}


static int read_bytes(const char *path, uint8_t *data, size_t count)
{
    FILE *file = fopen(path, "rb");
    int result = 0;

    if (!file)
        return -1;
    if (fread(data, 1U, count, file) != count || fgetc(file) != EOF)
        result = -1;
    if (fclose(file) != 0)
        result = -1;
    return result;
}


static int load_yunet_outputs(void)
{
    const float *outputs[FR_YUNET_OUTPUTS];
    size_t index;
    for (index = 0; index < FR_YUNET_OUTPUTS; ++index)
        outputs[index] = g_face.yunet_outputs[index];
    return pw_request(&g_face.yunet_worker, ++g_face.yunet_worker.next_id,
                                    g_face.yunet_input,
                                    3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float),
                                    (float *const *)outputs, yunet_output_bytes);
}

static float face_sharpness(const uint8_t *frame_y, const struct fr_face *face)
{
    int left = (int)face->x;
    int top = (int)face->y;
    int right = (int)(face->x + face->w);
    int bottom = (int)(face->y + face->h);
    uint64_t sum = 0U;
    uint64_t samples = 0U;
    int y;

    if (left < 1)
        left = 1;
    if (top < 1)
        top = 1;
    if (right >= g_face.width)
        right = g_face.width - 1;
    if (bottom >= g_face.height)
        bottom = g_face.height - 1;
    for (y = top; y < bottom; y += 4) {
        int x;
        for (x = left; x < right; x += 4) {
            int current = frame_y[y * g_face.width + x];
            int prior = frame_y[y * g_face.width + x - 1];
            sum += (uint64_t)abs(current - prior);
            ++samples;
        }
    }
    return samples ? (float)sum / (float)samples : 0.0f;
}

static int run_sface_input(const float *input,
                           float embedding[FR_EMBEDDING_SIZE])
{
    uint64_t begin;

    pthread_mutex_lock(&g_face.sface_mutex);
    const uint64_t request_id = ++g_face.sface_worker.next_id;
    begin = monotonic_ns();
    if (pw_request(&g_face.sface_worker, request_id, input,
                                  3U * FR_SFACE_SIZE * FR_SFACE_SIZE * sizeof(float),
                                  (float *const[]){embedding},
                                  (const size_t[]){FR_EMBEDDING_SIZE * sizeof(float)}) < 0) {
        int saved_errno = errno;
        pthread_mutex_unlock(&g_face.sface_mutex);
        runtime_failed("sface_worker", request_id, saved_errno);
        errno = saved_errno;
        return -1;
    }
    metric_add(&g_face.stage.sface_runtime, elapsed_ms(begin, monotonic_ns()));
    if (fr_embedding_normalize(embedding, FR_EMBEDDING_SIZE) < 0)
        goto fail;
    metric_add(&g_face.stage.sface_output_read, elapsed_ms(begin, monotonic_ns()));
    pthread_mutex_unlock(&g_face.sface_mutex);
    return 0;
fail:
    pthread_mutex_unlock(&g_face.sface_mutex);
    return -1;
}

static int import_photo_embedding(void *opaque, size_t frame_index,
    float embedding[FR_EMBEDDING_SIZE], char reason[32])
{
    struct fr_face faces[FR_E2E_MAX_FACES];
    uint8_t *rgb = NULL;
    uint8_t *base = NULL;
    float *aligned = NULL;
    int detected;
    int result = -1;

    (void)opaque;
    rgb = malloc(FR_PHOTO_BATCH_BYTES);
    base = rgb;
    if (frame_index >= FR_ENROLL_MAX_SAMPLES ||
        !rgb || read_bytes(FR_PHOTO_INPUT, rgb, FR_PHOTO_BATCH_BYTES) < 0) {
        (void)unlink(FR_PHOTO_INPUT);
        fr_copy(reason, 32U, "BAD_SIZE");
        goto done;
    }
    if (frame_index + 1U == FR_ENROLL_MAX_SAMPLES)
        (void)unlink(FR_PHOTO_INPUT);
    rgb += frame_index * FR_PHOTO_BYTES;
    pthread_mutex_lock(&g_face.yunet_mutex);
    if (fr_rgb_to_bgr_nchw(rgb, FR_YUNET_SIZE, FR_YUNET_SIZE,
                           g_face.yunet_input, FR_YUNET_SIZE,
                           FR_YUNET_SIZE) < 0) {
        fr_copy(reason, 32U, "PREPROCESS");
        goto unlock_yunet;
    }
    if (load_yunet_outputs() < 0) {
        fr_copy(reason, 32U, "YUNET");
        goto unlock_yunet;
    }
    detected = fr_yunet_decode_all((const float *const *)g_face.yunet_outputs,
                                   0.6f, 0.3f, faces, FR_E2E_MAX_FACES);
    pthread_mutex_unlock(&g_face.yunet_mutex);
    if (detected != 1) {
        fr_copy(reason, 32U, detected == 0 ? "NO_FACE" : "MULTIPLE_FACES");
        goto done;
    }
    if (faces[0].score < 0.8f) {
        fr_copy(reason, 32U, "LOW_SCORE");
        goto done;
    }
    if (ai_debug_env("FR_DIAG_ID_LOG")) {
        float yaw = 0.0f, roll = 0.0f, pitch = 0.0f;
        int k;

        (void)fr_face_pose(&faces[0], &yaw, &roll, &pitch);
        printf("[PHOTO_POSE] frame=%zu yaw=%.2f roll=%.2f pitch=%.2f lm=",
               frame_index, yaw, roll, pitch);
        for (k = 0; k < 10; ++k)
            printf("%s%.1f", k ? "," : "", faces[0].landmarks[k]);
        printf(" box=%.1f,%.1f,%.1f,%.1f\n", faces[0].x, faces[0].y,
               faces[0].w, faces[0].h);
    }
    if (!fr_face_is_frontal(&faces[0])) {
        fr_copy(reason, 32U, "NOT_FRONTAL");
        goto done;
    }
    /* Recognition owns g_face.sface_input outside its worker mutex. */
    aligned = malloc(3U * FR_SFACE_SIZE * FR_SFACE_SIZE * sizeof(float));
    if (!aligned) {
        fr_copy(reason, 32U, "MEMORY");
        goto done;
    }
    if (fr_align_rgb_to_rgb_nchw(rgb, FR_YUNET_SIZE, FR_YUNET_SIZE,
                                 &faces[0], aligned) < 0) {
        fr_copy(reason, 32U, "ALIGN");
        goto done;
    }
    if (run_sface_input(aligned, embedding) < 0) {
        fr_copy(reason, 32U, "SFACE");
        goto done;
    }
    fr_copy(reason, 32U, "OK");
    result = 0;
    goto done;
unlock_yunet:
    pthread_mutex_unlock(&g_face.yunet_mutex);
done:
    free(aligned);
    free(base);
    return result;
}

static void publish_result_locked(uint32_t sequence)
{
    struct fr_e2e_snapshot snapshot;

    (void)fr_e2e_engine_snapshot(&g_face.engine, &snapshot);
    snapshot.sequence = sequence;
    pthread_mutex_lock(&g_face.result_mutex);
    g_face.result = snapshot;
    pthread_mutex_unlock(&g_face.result_mutex);
}

static void process_frame(const uint8_t *frame_y, const uint8_t *frame_uv,
                          const float *artvg_input, uint32_t sequence)
{
    struct fr_face faces[FR_E2E_MAX_FACES];
    struct fr_gallery gallery_snapshot;
    struct fr_track candidate;
    struct fr_recognition_job job;
    uint64_t begin = monotonic_ns();
    uint64_t stage_begin;
    int detected;

    if (g_face.detector_only_bench && g_face.detector_only_count >= 80U)
        return;
    memset(&candidate, 0, sizeof(candidate));
    pthread_mutex_lock(&g_face.yunet_mutex);
    stage_begin = monotonic_ns();
    if (artvg_input)
        memcpy(g_face.yunet_input, artvg_input,
               3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float));
    else if (fr_nv16_to_bgr_nchw(frame_y, frame_uv,
                                 g_face.width, g_face.height,
                                 g_face.yunet_input,
                                 FR_YUNET_SIZE, FR_YUNET_SIZE) < 0)
        goto done_yunet;
    metric_add(&g_face.stage.yunet_preprocess,
               elapsed_ms(stage_begin, monotonic_ns()));
    if (ai_debug_env("FR_DIAG_INPUT") && g_face.yunet_worker.next_id == 0) {
        FILE *dump = fopen(FR_WORK_ROOT "/diag-input.f32", "wb");
        if (dump) {
            fwrite(g_face.yunet_input, sizeof(float),
                   3U * FR_YUNET_SIZE * FR_YUNET_SIZE, dump);
            fclose(dump);
        }
    }
    stage_begin = monotonic_ns();
    if (pw_request(&g_face.yunet_worker, ++g_face.yunet_worker.next_id,
                                 g_face.yunet_input,
                                 3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float),
                                 (float *const *)g_face.yunet_outputs,
                                 yunet_output_bytes) < 0) {
        int error_number = errno;

        /* face_e2e_stop() shuts the socket down on purpose; only report real failures. */
        if (atomic_load(&g_face.lifecycle.running))
            printf("[FACE] seq=%u ERROR yunet_worker errno=%d\n", sequence, error_number);
        runtime_failed("yunet_worker", g_face.yunet_worker.next_id, error_number);
        goto done_yunet;
    }
    metric_add(&g_face.stage.yunet_runtime, elapsed_ms(stage_begin, monotonic_ns()));
    if (g_face.detector_only_bench) {
        ++g_face.detector_only_count;
        pthread_mutex_unlock(&g_face.yunet_mutex);
        return;
    }
    metric_add(&g_face.stage.yunet_output_read,
               elapsed_ms(stage_begin, monotonic_ns()));
    stage_begin = monotonic_ns();
    detected = fr_yunet_decode_all((const float *const *)g_face.yunet_outputs,
                                   0.6f, 0.3f, faces, FR_E2E_MAX_FACES);
    pthread_mutex_unlock(&g_face.yunet_mutex);
    if (detected < 0)
        return;
    metric_add(&g_face.stage.yunet_decode,
               elapsed_ms(stage_begin, monotonic_ns()));
    if (fr_control_gallery_snapshot(&g_face.control, &gallery_snapshot) < 0)
        return;
    stage_begin = monotonic_ns();
    pthread_mutex_lock(&g_face.engine_mutex);
    if (fr_e2e_engine_detect(&g_face.engine, &gallery_snapshot, faces,
                             (size_t)detected, monotonic_ms(), &candidate) < 0) {
        pthread_mutex_unlock(&g_face.engine_mutex);
        return;
    }
    publish_result_locked(sequence);
    pthread_mutex_unlock(&g_face.engine_mutex);
    metric_add(&g_face.stage.gallery_track,
               elapsed_ms(stage_begin, monotonic_ns()));
    if (ai_debug_env("FR_DIAG_INPUT"))
        printf("[DIAG] seq=%u detected=%d candidate=%u\n",
               sequence, detected, candidate.track_id);
    if (candidate.track_id != 0U) {
        memset(&job, 0, sizeof(job));
        job.track_id = candidate.track_id;
        job.track_generation = candidate.generation;
        job.frame_sequence = sequence;
        job.face_count = (uint32_t)detected;
        job.face = candidate.face;
        job.sharpness = frame_y ? face_sharpness(frame_y, &candidate.face) : 0.0f;
        stage_begin = monotonic_ns();
        if (fr_align_nv16_to_rgb_nchw(frame_y, frame_uv,
                                      g_face.width, g_face.height,
                                      &candidate.face, job.input) == 0) {
            metric_add(&g_face.stage.sface_align,
                       elapsed_ms(stage_begin, monotonic_ns()));
            struct fr_recognition_submit_result submit =
                fr_recognition_queue_submit_latest(&g_face.recognition, &job);
            if (submit.evicted) {
                pthread_mutex_lock(&g_face.engine_mutex);
                fr_track_finish_recognition(&g_face.engine.tracker,
                                            submit.evicted_track_id,
                                            submit.evicted_generation);
                pthread_mutex_unlock(&g_face.engine_mutex);
            }
            if (!submit.accepted) {
                pthread_mutex_lock(&g_face.engine_mutex);
                fr_track_finish_recognition(&g_face.engine.tracker,
                                            candidate.track_id,
                                            candidate.generation);
                pthread_mutex_unlock(&g_face.engine_mutex);
            }
        } else {
            pthread_mutex_lock(&g_face.engine_mutex);
            fr_track_finish_recognition(&g_face.engine.tracker,
                                        candidate.track_id,
                                        candidate.generation);
            pthread_mutex_unlock(&g_face.engine_mutex);
        }
    }
    /* Frames without a face never reach recognition; report NO_FACE here so
     * enrolment gives feedback and still times out with nobody in view. */
    if (detected == 0 && fr_control_enroll_is_active(&g_face.control))
        (void)fr_control_enroll_reject(&g_face.control, "NO_FACE",
                                       monotonic_ms());
    if (ai_debug_env("FR_DIAG_FRAME_LOG"))
        printf("[FACE] seq=%u faces=%d total_ms=%.3f\n", sequence, detected,
               elapsed_ms(begin, monotonic_ns()));
    return;
done_yunet:
    pthread_mutex_unlock(&g_face.yunet_mutex);
}

/* FR_DIAG_ID_LOG=1: one line per recognition result, carrying the same
 * decision the OSD label shows, so recognition can be checked from the log. */
static void log_identity_locked(uint32_t track_id)
{
    size_t i;
    float yaw = 0.0f, roll = 0.0f, pitch = 0.0f;

    for (i = 0U; i < FR_TRACK_MAX; ++i) {
        const struct fr_track *track = &g_face.engine.tracker.tracks[i];
        const struct fr_identity_decision *d = &track->decision;

        if (track->track_id != track_id)
            continue;
        (void)fr_face_pose(&track->face, &yaw, &roll, &pitch);
        printf("[FACE_ID] track=%u label=%s person=%u stable=%d "
               "cosine=%.3f runner_up=%.3f reason=%s yaw=%.2f roll=%.2f "
               "pitch=%.2f frontal=%d\n",
               track_id,
               (d->stable && d->person_id) ? d->alias : "UNKNOWN",
               d->person_id, d->stable, d->best_cosine, d->runner_up_cosine,
               d->reason ? d->reason : "-", yaw, roll, pitch,
               fr_face_is_frontal(&track->face));
        return;
    }
}

static void *recognition_main(void *argument)
{
    struct fr_recognition_job job;

    (void)argument;
    if (setpriority(PRIO_PROCESS, 0, 10) < 0)
        printf("[FACE] recognition priority errno=%d\n", errno);
    while (fr_recognition_queue_claim(&g_face.recognition, &job) == 1) {
        float embedding[FR_EMBEDDING_SIZE];
        struct fr_gallery gallery_snapshot;

        if (run_sface_input(job.input, embedding) == 0 &&
            fr_control_gallery_snapshot(&g_face.control, &gallery_snapshot) == 0) {
            pthread_mutex_lock(&g_face.engine_mutex);
            (void)fr_e2e_engine_apply_identity(&g_face.engine,
                                               &gallery_snapshot,
                                               job.track_id,
                                               job.track_generation,
                                               embedding);
            if (ai_debug_env("FR_DIAG_ID_LOG"))
                log_identity_locked(job.track_id);
            publish_result_locked(g_face.result.sequence);
            pthread_mutex_unlock(&g_face.engine_mutex);
            if (fr_control_enroll_is_active(&g_face.control))
                (void)fr_control_enroll_observe(&g_face.control, embedding,
                                                job.face_count, job.face.score,
                                                job.face.w, job.face.h,
                                                fr_face_is_frontal(&job.face),
                                                job.sharpness,
                                                monotonic_ms());
        } else {
            pthread_mutex_lock(&g_face.engine_mutex);
            fr_track_finish_recognition(&g_face.engine.tracker,
                                        job.track_id,
                                        job.track_generation);
            pthread_mutex_unlock(&g_face.engine_mutex);
        }
        fr_recognition_queue_complete(&g_face.recognition, job.track_id,
                                      job.track_generation);
    }
    return NULL;
}

static void *inference_main(void *argument)
{
    (void)argument;
    if (setpriority(PRIO_PROCESS, 0, 10) < 0)
        printf("[FACE] inference priority errno=%d\n", errno);
    for (;;) {
        uint32_t sequence;
        int slot;

        pthread_mutex_lock(&g_face.frames.mutex);
        while (atomic_load(&g_face.lifecycle.running) &&
               g_face.frames.pending_slot < 0)
            pthread_cond_wait(&g_face.frames.cond, &g_face.frames.mutex);
        pthread_mutex_unlock(&g_face.frames.mutex);
        if (!atomic_load(&g_face.lifecycle.running))
            break;
        slot = fr_e2e_frame_claim_consume(&g_face.frames, &sequence);
        if (slot < 0)
            continue;
        if (g_face.cpu_preprocess) {
            process_frame(g_face.slot_y[slot], g_face.slot_uv[slot], NULL,
                          sequence);
        } else {
            struct video_plane input[2] = {
                {.fd = -1, .len = (uint32_t)(g_face.width * g_face.height),
                 .vaddr = (char *)g_face.slot_y[slot]},
                {.fd = -1, .len = (uint32_t)(g_face.width * g_face.height),
                 .vaddr = (char *)g_face.slot_uv[slot]}
            };
            pthread_mutex_lock(&g_face.artvg_mutex);
            if (fr_artvg_resize_nv16(slot, input) < 0 ||
                fr_artvg_read_bgr_nchw(slot, g_face.slot_yunet[slot]) < 0) {
                pthread_mutex_unlock(&g_face.artvg_mutex);
                fr_e2e_frame_release_consume(&g_face.frames, slot);
                continue;
            }
            pthread_mutex_unlock(&g_face.artvg_mutex);
            process_frame(g_face.slot_y[slot], g_face.slot_uv[slot],
                          g_face.slot_yunet[slot], sequence);
        }
        fr_e2e_frame_release_consume(&g_face.frames, slot);
    }
    return NULL;
}

static void *control_main(void *argument)
{
    (void)argument;
    (void)fr_control_serve(&g_face.control, FR_CONTROL_SOCKET,
                           &g_face.lifecycle.running);
    return NULL;
}

static void free_buffers(void)
{
    int index;

    for (index = 0; index < FR_YUNET_OUTPUTS; ++index)
        free(g_face.yunet_outputs[index]);
    free(g_face.sface_input);
    free(g_face.yunet_input);

    for (index = 0; index < (int)FR_E2E_FRAME_SLOTS; ++index) {
        free(g_face.slot_yunet[index]);
        free(g_face.slot_uv[index]);
        free(g_face.slot_y[index]);
    }
}

static int allocate_buffers(size_t plane_bytes)
{
    int index;

    for (index = 0; index < (int)FR_E2E_FRAME_SLOTS; ++index) {
        g_face.slot_y[index] = malloc(plane_bytes);
        g_face.slot_uv[index] = malloc(plane_bytes);
        g_face.slot_yunet[index] =
            malloc(3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float));
    }

    g_face.yunet_input = malloc(3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float));
    g_face.sface_input = malloc(3U * FR_SFACE_SIZE * FR_SFACE_SIZE * sizeof(float));
    for (index = 0; index < FR_YUNET_OUTPUTS; ++index)
        g_face.yunet_outputs[index] =
            malloc(yunet_output_bytes[index]);
    if (!g_face.yunet_input || !g_face.sface_input)
        return -1;
    for (index = 0; index < (int)FR_E2E_FRAME_SLOTS; ++index)
        if (!g_face.slot_y[index] || !g_face.slot_uv[index] ||
            !g_face.slot_yunet[index])
            return -1;
    for (index = 0; index < FR_YUNET_OUTPUTS; ++index)
        if (!g_face.yunet_outputs[index])
            return -1;
    return 0;
}

static const uint8_t fr_sface_contract_fingerprint[FR_GALLERY_FINGERPRINT_SIZE] = {
    0xbf, 0x33, 0xc7, 0x55, 0x2a, 0x25, 0xc6, 0x05,
    0x22, 0xba, 0x44, 0x31, 0xda, 0x28, 0xdb, 0x6e,
    0xf7, 0xf0, 0x06, 0xb6, 0xd2, 0xa8, 0x30, 0x20,
    0xe7, 0x30, 0x23, 0xa2, 0x78, 0x70, 0xda, 0xb1,
};

static int start_workers(void)
{
    const char *ya[] = {FR_YUNET_RUNTIME, FR_YUNET_MODEL, "--fd", "0", NULL};
    const char *sa[] = {FR_SFACE_RUNTIME, FR_SFACE_MODEL, "--fd", "0", NULL};
    if (pw_start(&g_face.yunet_worker, ya,
                                    3U * FR_YUNET_SIZE * FR_YUNET_SIZE * sizeof(float),
                                    FR_YUNET_OUTPUTS, yunet_output_bytes,
                                    FR_RUNTIME_TIMEOUT_MS) < 0)
        return -1;
    if (pw_start(&g_face.sface_worker, sa,
                                    3U * FR_SFACE_SIZE * FR_SFACE_SIZE * sizeof(float),
                                    1U, (const size_t[]){FR_EMBEDDING_SIZE * sizeof(float)},
                                    FR_RUNTIME_TIMEOUT_MS) < 0) {
        (void)pw_stop(&g_face.yunet_worker); return -1;
    }
    if (pw_priority(&g_face.yunet_worker, 10) < 0 ||
        pw_priority(&g_face.sface_worker, 10) < 0)
        printf("[FACE] worker priority errno=%d\n", errno);
    return 0;
}

static void stop_workers(void)
{
    (void)pw_stop(&g_face.sface_worker);
    (void)pw_stop(&g_face.yunet_worker);
}

/* No threads or admitted callbacks may remain when releasing resources.
 * Both failed startup and normal stop use this reverse-order unwind. */
static void release_resources(void)
{
    enum fr_init_stage stage = g_face.init_stage;

    if (stage >= FR_INIT_WORKERS)
        stop_workers();
    if (stage >= FR_INIT_SFACE_MUTEX)
        pthread_mutex_destroy(&g_face.sface_mutex);
    if (stage >= FR_INIT_YUNET_MUTEX)
        pthread_mutex_destroy(&g_face.yunet_mutex);
    if (stage >= FR_INIT_ENGINE_MUTEX)
        pthread_mutex_destroy(&g_face.engine_mutex);
    if (stage >= FR_INIT_METRIC_MUTEX)
        pthread_mutex_destroy(&g_face.metric_mutex);
    if (stage >= FR_INIT_RESULT_MUTEX)
        pthread_mutex_destroy(&g_face.result_mutex);
    if (stage >= FR_INIT_LIFECYCLE)
        fr_e2e_lifecycle_destroy(&g_face.lifecycle);
    if (stage >= FR_INIT_RECOGNITION)
        fr_recognition_queue_destroy(&g_face.recognition);
    if (stage >= FR_INIT_FRAMES)
        fr_e2e_frame_queue_destroy(&g_face.frames);
    if (stage >= FR_INIT_CONTROL)
        fr_control_destroy(&g_face.control);
    fr_storage_close(&g_storage);
    if (stage >= FR_INIT_ARTVG_MUTEX)
        pthread_mutex_destroy(&g_face.artvg_mutex);
    if (stage >= FR_INIT_ARTVG)
        fr_artvg_destroy();
    if (stage >= FR_INIT_BUFFERS)
        free_buffers();
    memset(&g_face, 0, sizeof(g_face));
}

/* Start-up checks that need no cleanup beyond fr_storage_close(): geometry, work dirs, storage, models. */
static int e2e_prepare_start(int width, int height)
{
    const char *persist_root;

    if (width <= 0 || height <= 0)
        return -1;
    if (mkdir(FR_WORK_ROOT, 0755) < 0 && errno != EEXIST)
        return -1;
    persist_root = getenv("FR_PERSIST_ROOT");
    if (!persist_root && access("/mnt/user", F_OK) == 0 &&
        fr_storage_is_mountpoint("/mnt/user"))
        persist_root = "/mnt/user";
    if (fr_storage_open(&g_storage, persist_root, FR_STATE_ROOT) < 0) {
        fprintf(stderr, "[FACE] storage unavailable/unsafe; refusing startup\n");
        return -1;
    }
    if (mkdir(FR_YUNET_WORK, 0755) < 0 && errno != EEXIST)
        return -1;
    if (mkdir(FR_SFACE_WORK, 0755) < 0 && errno != EEXIST)
        return -1;
    if (access(FR_YUNET_RUNTIME, X_OK) < 0 || access(FR_YUNET_MODEL, R_OK) < 0 ||
        access(FR_SFACE_RUNTIME, X_OK) < 0 || access(FR_SFACE_MODEL, R_OK) < 0)
        return -1;
    return 0;
}

int face_e2e_start(int width, int height)
{
    size_t plane_bytes;

    pthread_mutex_lock(&g_api_mutex);
    if (g_api_state == FR_E2E_RUNNING) {
        pthread_mutex_unlock(&g_api_mutex);
        return 0;
    }
    if (g_api_state != FR_E2E_STOPPED) {
        pthread_mutex_unlock(&g_api_mutex);
        return -1;
    }
    g_api_state = FR_E2E_STARTING;
    pthread_mutex_unlock(&g_api_mutex);
    atomic_init(&g_face.failed, 0);
    g_face.yunet_worker.fd = g_face.sface_worker.fd = -1;
    g_face.yunet_worker.pid = g_face.sface_worker.pid = -1;
    if (e2e_prepare_start(width, height) < 0)
        goto fail_api;
    plane_bytes = (size_t)width * (size_t)height;
    /* Allocation may fail after creating only some buffers. */
    g_face.init_stage = FR_INIT_BUFFERS;
    if (allocate_buffers(plane_bytes) < 0)
        goto fail_resources;
    g_face.width = width;
    g_face.height = height;
    g_face.cpu_preprocess = ai_debug_env("FR_PREPROCESS_CPU") != NULL;
    g_face.detector_only_bench = ai_debug_env("FR_BENCH_YUNET_ONLY") != NULL;
    printf("[FACE] preprocess=%s\n", g_face.cpu_preprocess ? "cpu" : "artvg");
    if (fr_artvg_init(width, height) < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_ARTVG;
    if (pthread_mutex_init(&g_face.artvg_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_ARTVG_MUTEX;
    fr_render_fps_init(&g_face.render_fps, monotonic_ns());
    fr_gallery_init(&g_face.gallery, fr_sface_contract_fingerprint);
    if (fr_gallery_load(&g_face.gallery, g_storage.gallery_path,
                        fr_sface_contract_fingerprint) < 0) {
        if (errno == ENOENT) {
            fr_gallery_init(&g_face.gallery, fr_sface_contract_fingerprint);
            printf("[FACE] gallery absent; using empty gallery (UNKNOWN)\n");
        } else {
            g_face.gallery.mode = FR_GALLERY_RECOVERY_READ_ONLY;
            printf("[FACE] gallery invalid/unavailable; recovery read-only UNKNOWN\n");
        }
    }
    if (fr_control_init_storage(&g_face.control, &g_face.gallery, &g_storage) < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_CONTROL;
    fr_control_set_photo_import_hook(&g_face.control,
                                     import_photo_embedding, NULL);
    fr_e2e_engine_init(&g_face.engine, NULL, width, height);
    if (fr_e2e_frame_queue_init(&g_face.frames) < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_FRAMES;
    if (fr_recognition_queue_init(&g_face.recognition) < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_RECOGNITION;
    if (fr_e2e_lifecycle_init(&g_face.lifecycle) < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_LIFECYCLE;
    if (pthread_mutex_init(&g_face.result_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_RESULT_MUTEX;
    if (pthread_mutex_init(&g_face.metric_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_METRIC_MUTEX;
    if (pthread_mutex_init(&g_face.engine_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_ENGINE_MUTEX;
    if (pthread_mutex_init(&g_face.yunet_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_YUNET_MUTEX;
    if (pthread_mutex_init(&g_face.sface_mutex, NULL) != 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_SFACE_MUTEX;
    if (start_workers() < 0)
        goto fail_resources;
    g_face.init_stage = FR_INIT_WORKERS;
    g_face.lifecycle.state = FR_E2E_RUNNING;
    atomic_store(&g_face.lifecycle.running, 1);
    if (pthread_create(&g_face.inference_thread, NULL, inference_main, NULL) != 0)
        goto fail_resources;
    if (pthread_create(&g_face.recognition_thread, NULL,
                       recognition_main, NULL) != 0)
        goto fail_inference;
    g_face.recognition_started = 1;
    if (pthread_create(&g_face.control_thread, NULL, control_main, NULL) != 0)
        goto fail_recognition;
    g_face.control_started = 1;
    pthread_mutex_lock(&g_api_mutex);
    g_api_state = FR_E2E_RUNNING;
    pthread_mutex_unlock(&g_api_mutex);
    printf("[FACE] YuNet/SFace parallel workers enabled no fixed rate caps\n");
    return 0;

fail_recognition:
    atomic_store(&g_face.lifecycle.running, 0);
    fr_recognition_queue_stop(&g_face.recognition);
    pthread_join(g_face.recognition_thread, NULL);
fail_inference:
    atomic_store(&g_face.lifecycle.running, 0);
    pthread_mutex_lock(&g_face.frames.mutex);
    pthread_cond_broadcast(&g_face.frames.cond);
    pthread_mutex_unlock(&g_face.frames.mutex);
    pthread_join(g_face.inference_thread, NULL);
fail_resources:
    release_resources();
fail_api:
    fr_storage_close(&g_storage);
    pthread_mutex_lock(&g_api_mutex);
    g_api_state = FR_E2E_STOPPED;
    pthread_mutex_unlock(&g_api_mutex);
    return -1;
}

int face_e2e_stop(void)
{
    int failed;

    pthread_mutex_lock(&g_api_mutex);
    if (g_api_state != FR_E2E_RUNNING) {
        pthread_mutex_unlock(&g_api_mutex);
        return 0;
    }
    g_api_state = FR_E2E_STOPPING;
    pthread_mutex_lock(&g_face.lifecycle.mutex);
    g_face.lifecycle.state = FR_E2E_STOPPING;
    atomic_store(&g_face.lifecycle.running, 0);
    pthread_mutex_unlock(&g_face.lifecycle.mutex);
    pthread_mutex_unlock(&g_api_mutex);

    pthread_mutex_lock(&g_face.frames.mutex);
    pthread_cond_broadcast(&g_face.frames.cond);
    pthread_mutex_unlock(&g_face.frames.mutex);
    fr_recognition_queue_stop(&g_face.recognition);
    /* Wake an in-flight socket transaction before joining its owner. Keep
     * fd/pid ownership with stop_workers after both inference threads exit. */
    if (g_face.yunet_worker.fd >= 0)
        (void)shutdown(g_face.yunet_worker.fd, SHUT_RDWR);
    if (g_face.sface_worker.fd >= 0)
        (void)shutdown(g_face.sface_worker.fd, SHUT_RDWR);
    pthread_join(g_face.inference_thread, NULL);
    if (g_face.recognition_started)
        pthread_join(g_face.recognition_thread, NULL);
    if (g_face.control_started)
        pthread_join(g_face.control_thread, NULL);

    pthread_mutex_lock(&g_face.lifecycle.mutex);
    while (g_face.lifecycle.submit_inflight != 0U ||
           g_face.lifecycle.overlay_inflight != 0U)
        pthread_cond_wait(&g_face.lifecycle.cond, &g_face.lifecycle.mutex);
    pthread_mutex_unlock(&g_face.lifecycle.mutex);
    pthread_mutex_lock(&g_face.frames.mutex);
    if (g_face.frames.pending_slot >= 0) {
        g_face.frames.state[g_face.frames.pending_slot] = FR_E2E_SLOT_FREE;
        g_face.frames.pending_slot = -1;
    }
    pthread_mutex_unlock(&g_face.frames.mutex);

    pthread_mutex_lock(&g_face.metric_mutex);
    printf("[FACE] stop submit count=%llu skips=%llu sum_ms=%.3f max_ms=%.3f "
           "overlay count=%llu skips=%llu sum_ms=%.3f max_ms=%.3f\n",
           (unsigned long long)g_face.submit_metric.count,
           (unsigned long long)g_face.submit_metric.skips,
           g_face.submit_metric.sum_ms, g_face.submit_metric.max_ms,
           (unsigned long long)g_face.overlay_metric.count,
           (unsigned long long)g_face.overlay_metric.skips,
           g_face.overlay_metric.sum_ms, g_face.overlay_metric.max_ms);

    print_metric("yunet_preprocess", &g_face.stage.yunet_preprocess);
    print_metric("yunet_input_write", &g_face.stage.yunet_input_write);
    print_metric("yunet_runtime", &g_face.stage.yunet_runtime);
    print_metric("yunet_graph", &g_face.stage.yunet_graph);
    print_metric("yunet_output_read", &g_face.stage.yunet_output_read);
    print_metric("yunet_decode", &g_face.stage.yunet_decode);
    print_metric("sface_align", &g_face.stage.sface_align);
    print_metric("sface_input_write", &g_face.stage.sface_input_write);
    print_metric("sface_runtime", &g_face.stage.sface_runtime);
    print_metric("sface_graph", &g_face.stage.sface_graph);
    print_metric("sface_output_read", &g_face.stage.sface_output_read);
    print_metric("gallery_track", &g_face.stage.gallery_track);
    print_metric("overlay_snapshot", &g_face.stage.overlay_snapshot);
    print_metric("overlay_dma_begin", &g_face.stage.overlay_dma_begin);
    print_metric("overlay_osd", &g_face.stage.overlay_osd);
    print_metric("overlay_dma_end", &g_face.stage.overlay_dma_end);
    pthread_mutex_unlock(&g_face.metric_mutex);
    printf("[FACE_TIMING] recognition_queue dropped=%llu\n",
           (unsigned long long)fr_recognition_queue_dropped(&g_face.recognition));
    printf("[FACE_TIMING] runtime_overlap_count=%llu\n",
           (unsigned long long)g_face.runtime_overlap_count);
    failed = atomic_load(&g_face.failed);
    release_resources();
    pthread_mutex_lock(&g_api_mutex);
    g_api_state = FR_E2E_STOPPED;
    pthread_mutex_unlock(&g_api_mutex);
    return failed ? -1 : 0;
}

int face_e2e_failed(void)
{
    if (!atomic_load(&g_face.failed) &&
        pw_exited(&g_face.yunet_worker))
        runtime_failed("yunet_worker", g_face.yunet_worker.next_id, ECHILD);
    if (!atomic_load(&g_face.failed) &&
        pw_exited(&g_face.sface_worker))
        runtime_failed("sface_worker", g_face.sface_worker.next_id, ECHILD);
    return atomic_load(&g_face.failed);
}

static int dma_sync_plane(const struct video_plane *plane, uint64_t flags)
{
    struct dma_buf_sync sync = {.flags = flags};

    return ioctl(plane->fd, DMA_BUF_IOCTL_SYNC, &sync);
}

static void dma_end_attempt(const struct video_plane *plane, uint64_t direction,
                            int plane_index)
{
    int saved_errno = errno;
    if (dma_sync_plane(plane, direction | DMA_BUF_SYNC_END) < 0)
        printf("[FACE] DMA end failed plane=%d errno=%d\n", plane_index, errno);
    errno = saved_errno;
}

void face_e2e_submit(struct video_plane *planes, uint32_t sequence)
{
    size_t plane_bytes;
    uint64_t begin;
    int slot;
    int y_acquired = 0;
    int uv_acquired = 0;
    int copied = 0;

    if (!callback_enter(0))
        return;
    if (!planes || !planes[0].vaddr || !planes[1].vaddr) {
        callback_leave(0);
        return;
    }
    begin = monotonic_ns();
    plane_bytes = (size_t)g_face.width * (size_t)g_face.height;
    slot = fr_e2e_frame_claim_fill(&g_face.frames);
    if (planes[0].len < plane_bytes || planes[1].len < plane_bytes || slot < 0) {
        if (slot >= 0)
            fr_e2e_frame_abort_fill(&g_face.frames, slot);
        metric_skip(&g_face.submit_metric);
        callback_leave(0);
        return;
    }
    if (dma_sync_plane(&planes[0], DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START) < 0)
        goto end;
    y_acquired = 1;
    if (dma_sync_plane(&planes[1], DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START) < 0)
        goto end;
    uv_acquired = 1;
    memcpy(g_face.slot_y[slot], planes[0].vaddr, plane_bytes);
    memcpy(g_face.slot_uv[slot], planes[1].vaddr, plane_bytes);
    copied = 1;
end:
    if (uv_acquired)
        dma_end_attempt(&planes[1], DMA_BUF_SYNC_READ, 1);
    if (y_acquired)
        dma_end_attempt(&planes[0], DMA_BUF_SYNC_READ, 0);
    if (copied)
        fr_e2e_frame_publish(&g_face.frames, slot, sequence);
    else
        fr_e2e_frame_abort_fill(&g_face.frames, slot);
    metric_add(&g_face.submit_metric, elapsed_ms(begin, monotonic_ns()));
    callback_leave(0);
}

void face_e2e_submit_artvg(struct video_plane *planes, uint32_t sequence)
{
    /* Resize only frames claimed by the inference consumer. */
    face_e2e_submit(planes, sequence);
}

void face_e2e_overlay(struct video_plane *planes)
{
    struct fr_e2e_snapshot snapshot;
    uint64_t begin;
    uint64_t stage_begin;
    float render_fps;
    size_t index;
    int y_acquired = 0;
    int uv_acquired = 0;

    if (!callback_enter(1))
        return;
    if (!planes || !planes[0].vaddr || !planes[1].vaddr) {
        callback_leave(1);
        return;
    }
    begin = monotonic_ns();
    if (planes[0].len < (size_t)g_face.width * (size_t)g_face.height ||
        planes[1].len < (size_t)g_face.width * (size_t)g_face.height ||
        pthread_mutex_trylock(&g_face.result_mutex) != 0) {
        metric_skip(&g_face.overlay_metric);
        callback_leave(1);
        return;
    }
    stage_begin = monotonic_ns();
    snapshot = g_face.result;
    pthread_mutex_unlock(&g_face.result_mutex);
    metric_add(&g_face.stage.overlay_snapshot,
               elapsed_ms(stage_begin, monotonic_ns()));
    render_fps = fr_render_fps_update(&g_face.render_fps, begin);
    stage_begin = monotonic_ns();
    if (dma_sync_plane(&planes[0], DMA_BUF_SYNC_WRITE | DMA_BUF_SYNC_START) < 0)
        goto end;
    y_acquired = 1;
    if (dma_sync_plane(&planes[1], DMA_BUF_SYNC_WRITE | DMA_BUF_SYNC_START) < 0)
        goto end;
    uv_acquired = 1;
    metric_add(&g_face.stage.overlay_dma_begin,
               elapsed_ms(stage_begin, monotonic_ns()));
    stage_begin = monotonic_ns();
    for (index = 0; index < snapshot.count; ++index)
        fr_draw_nv16_face_osd((uint8_t *)planes[0].vaddr,
                              (uint8_t *)planes[1].vaddr,
                              g_face.width, g_face.height,
                              &snapshot.tracks[index]);
    fr_draw_nv16_fps_osd((uint8_t *)planes[0].vaddr,
                         (uint8_t *)planes[1].vaddr,
                         g_face.width, g_face.height, render_fps);
    metric_add(&g_face.stage.overlay_osd,
               elapsed_ms(stage_begin, monotonic_ns()));
end:
    stage_begin = monotonic_ns();
    if (uv_acquired)
        dma_end_attempt(&planes[1], DMA_BUF_SYNC_WRITE, 1);
    if (y_acquired)
        dma_end_attempt(&planes[0], DMA_BUF_SYNC_WRITE, 0);
    metric_add(&g_face.stage.overlay_dma_end,
               elapsed_ms(stage_begin, monotonic_ns()));
    metric_add(&g_face.overlay_metric, elapsed_ms(begin, monotonic_ns()));
    callback_leave(1);
}
#endif
