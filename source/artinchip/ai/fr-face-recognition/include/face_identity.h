// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_IDENTITY_H
#define FACE_IDENTITY_H

#include <stddef.h>
#include <stdint.h>
#include "face_gallery.h"

#define FR_IDENTITY_THRESHOLD 0.40f
#define FR_IDENTITY_MARGIN 0.08f
#define FR_IDENTITY_WINDOW 5U
#define FR_IDENTITY_CONFIRM 3U
#define FR_IDENTITY_SWITCH 4U
#define FR_IDENTITY_MISSES 3U

struct fr_identity_decision {
    uint32_t person_id;
    char alias[FR_GALLERY_ALIAS_MAX + 1U];
    float best_cosine;
    float runner_up_cosine;
    int stable;
    const char *reason;
};

struct fr_identity_filter {
    uint32_t stable_id;
    uint32_t history[FR_IDENTITY_WINDOW];
    size_t used;
    size_t next;
    unsigned int unknown_streak;
};

int fr_identity_decide(const struct fr_gallery *gallery, const float *embedding,
                       float threshold, float margin, struct fr_identity_decision *decision);
void fr_identity_filter_init(struct fr_identity_filter *filter);
uint32_t fr_identity_filter_update(struct fr_identity_filter *filter, uint32_t raw_id);

#endif
