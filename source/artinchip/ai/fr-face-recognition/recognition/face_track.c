// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_track.h"
#include "fr_string.h"
#include "ai_debug.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>

static float iou(const struct fr_face *a, const struct fr_face *b)
{
    float left = fmaxf(a->x, b->x), top = fmaxf(a->y, b->y);
    float right = fminf(a->x + a->w, b->x + b->w);
    float bottom = fminf(a->y + a->h, b->y + b->h);
    float intersection = fmaxf(0, right - left) * fmaxf(0, bottom - top);
    float area = a->w * a->h + b->w * b->h - intersection;
    return area > 0 ? intersection / area : 0;
}

static float center_distance(const struct fr_face *a, const struct fr_face *b)
{
    float dx = (a->x + a->w * .5f) - (b->x + b->w * .5f);
    float dy = (a->y + a->h * .5f) - (b->y + b->h * .5f);
    float scale = fmaxf(fmaxf(a->w, a->h), fmaxf(b->w, b->h));
    return scale > 0 ? sqrtf(dx * dx + dy * dy) / scale : INFINITY;
}

void fr_track_manager_init(struct fr_track_manager *manager)
{
    if (!manager)
        return;
    memset(manager, 0, sizeof(*manager));
    manager->next_id = 1;
    manager->next_generation = 1;
}

int fr_track_update(struct fr_track_manager *manager, const struct fr_face *faces,
                    size_t face_count, uint64_t now_ms)
{
    unsigned char used[FR_TRACK_MAX] = {0};
    size_t i, j;
    if (!manager || (!faces && face_count))
        return -1;
    for (i = 0; i < manager->count;) {
        if (now_ms - manager->tracks[i].last_seen_ms > FR_TRACK_EXPIRE_MS) {
            memmove(&manager->tracks[i], &manager->tracks[i + 1],
                    (manager->count - i - 1) * sizeof(manager->tracks[0]));
            --manager->count;
        } else {
            manager->tracks[i].matched = 0;
            ++i;
        }
    }
    for (i = 0; i < face_count; ++i) {
        size_t best = FR_TRACK_MAX;
        float best_cost = INFINITY;
        for (j = 0; j < manager->count; ++j) {
            float overlap, distance, cost;
            if (used[j])
                continue;
            overlap = iou(&manager->tracks[j].face, &faces[i]);
            distance = center_distance(&manager->tracks[j].face, &faces[i]);
            if (overlap < .25f && distance > .35f)
                continue;
            cost = (1.0f - overlap) + distance;
            if (cost < best_cost) {
                best = j;
                best_cost = cost;
            }
        }
        if (best < FR_TRACK_MAX) {
            struct fr_track *track = &manager->tracks[best];
            float jump = center_distance(&track->face, &faces[i]);

            if (track->miss_count > 0U || jump > .20f) {
                fr_identity_filter_init(&track->identity);
                memset(&track->decision, 0, sizeof(track->decision));
            }
            track->face = faces[i];
            track->last_seen_ms = now_ms;
            track->miss_count = 0;
            track->matched = 1;
            used[best] = 1;
        } else if (manager->count < FR_TRACK_MAX) {
            struct fr_track *track;

            if (manager->next_id == 0U)
                return -1;
            track = &manager->tracks[manager->count++];
            memset(track, 0, sizeof(*track));
            track->track_id = manager->next_id++;
            if (manager->next_generation == 0U)
                return -1;
            track->generation = manager->next_generation++;
            track->face = faces[i];
            track->last_seen_ms = now_ms;
            track->matched = 1;
        }
    }
    for (i = 0; i < manager->count; ++i)
        if (!manager->tracks[i].matched)
            ++manager->tracks[i].miss_count;
    return (int)manager->count;
}

struct fr_track *fr_track_select_recognition(struct fr_track_manager *manager)
{
    size_t offset;
    static uint64_t sweep_last_ms;
    const char *sweep = ai_debug_env("FR_SWEEP_SFACE_HZ");
    double sweep_rate = sweep ? atof(sweep) : -1.0;
    if (!manager || manager->count == 0)
        return NULL;
    for (offset = 0; offset < manager->count; ++offset) {
        size_t index = (manager->round_robin + offset) % manager->count;
        struct fr_track *track = &manager->tracks[index];
        if (track->matched && !track->recognition_inflight) {
            if (sweep) {
                if (sweep_rate <= 0) continue;
                if (sweep_last_ms && track->last_seen_ms - sweep_last_ms <
                    (uint64_t)(1000.0 / sweep_rate)) continue;
                sweep_last_ms = track->last_seen_ms;
            }
            const char *rate = ai_debug_env("FR_SFACE_1FPS");
            if (rate && fr_strcmp(rate, "1") == 0 &&
                track->last_recognition_ms &&
                track->last_seen_ms - track->last_recognition_ms < 1000U)
                continue;
            track->last_recognition_ms = track->last_seen_ms;
            track->recognition_inflight = 1;
            manager->round_robin = (index + 1) % manager->count;
            return track;
        }
    }
    return NULL;
}

void fr_track_finish_recognition(struct fr_track_manager *manager,
                                 uint32_t track_id, uint32_t generation)
{
    size_t index;

    if (!manager)
        return;
    for (index = 0U; index < manager->count; ++index) {
        struct fr_track *track = &manager->tracks[index];
        if (track->track_id == track_id && track->generation == generation) {
            track->recognition_inflight = 0;
            return;
        }
    }
}

int fr_track_apply_identity(struct fr_track_manager *manager, uint32_t track_id,
                            uint32_t generation,
                            const struct fr_identity_decision *raw,
                            const struct fr_gallery *gallery)
{
    size_t index;

    if (!manager || !raw || !gallery)
        return -1;
    for (index = 0U; index < manager->count; ++index) {
        struct fr_track *track = &manager->tracks[index];
        uint32_t stable;

        if (track->track_id != track_id || track->generation != generation)
            continue;
        stable = fr_identity_filter_update(&track->identity, raw->person_id);
        track->decision = *raw;
        track->decision.stable = stable != 0U;
        if (stable == 0U) {
            track->decision.person_id = 0U;
            track->decision.alias[0] = '\0';
        } else if (stable != raw->person_id) {
            const struct fr_gallery_person *person = fr_gallery_find(gallery, stable);
            track->decision.person_id = stable;
            if (person)
                memcpy(track->decision.alias, person->alias,
                       sizeof(track->decision.alias));
        }
        track->recognition_inflight = 0;
        return 1;
    }
    return 0;
}
