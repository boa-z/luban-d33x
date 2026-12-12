// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_TRACK_H
#define FACE_TRACK_H

#include <stddef.h>
#include <stdint.h>
#include "face_e2e_core.h"
#include "face_identity.h"

#define FR_TRACK_MAX 4U
#define FR_TRACK_EXPIRE_MS 750U

struct fr_track {
    uint32_t track_id;
    uint32_t generation;
    struct fr_face face;
    uint64_t last_seen_ms;
    uint64_t last_recognition_ms;
    unsigned int miss_count;
    int matched;
    int recognition_inflight;
    struct fr_identity_filter identity;
    struct fr_identity_decision decision;
};

struct fr_track_manager {
    struct fr_track tracks[FR_TRACK_MAX];
    size_t count;
    uint32_t next_id;
    uint32_t next_generation;
    size_t round_robin;
};

void fr_track_manager_init(struct fr_track_manager *manager);
int fr_track_update(struct fr_track_manager *manager, const struct fr_face *faces,
                    size_t face_count, uint64_t now_ms);
struct fr_track *fr_track_select_recognition(struct fr_track_manager *manager);
int fr_track_apply_identity(struct fr_track_manager *manager, uint32_t track_id,
                            uint32_t generation,
                            const struct fr_identity_decision *raw,
                            const struct fr_gallery *gallery);
void fr_track_finish_recognition(struct fr_track_manager *manager,
                                 uint32_t track_id, uint32_t generation);

#endif
