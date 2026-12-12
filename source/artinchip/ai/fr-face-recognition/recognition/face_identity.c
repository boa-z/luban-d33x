// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "face_identity.h"
#include <math.h>
#include <string.h>

int fr_identity_decide(const struct fr_gallery *gallery, const float *embedding,
                       float threshold, float margin, struct fr_identity_decision *decision)
{
    double norm = 0; float best = -1, second = -1; const struct fr_gallery_person *winner = NULL;
    if (!gallery || !embedding || !decision) return -1;
    memset(decision, 0, sizeof(*decision)); decision->best_cosine = -1; decision->runner_up_cosine = -1;
    for (size_t i = 0; i < 128; ++i) { if (!isfinite(embedding[i])) return -1; norm += (double)embedding[i] * embedding[i]; }
    norm = sqrt(norm); if (norm < 1e-12) return -1;
    for (size_t n = 0; n < gallery->count; ++n) if (gallery->people[n].enabled) {
        float score = 0;
        for (size_t i = 0; i < 128; ++i) score += (embedding[i] / (float)norm) * gallery->people[n].embedding[i];
        if (score > best) { second = best; best = score; winner = &gallery->people[n]; }
        else if (score > second) second = score;
    }
    decision->best_cosine = best; decision->runner_up_cosine = second;
    if (!winner) { decision->reason = "EMPTY"; return 0; }
    if (best < threshold) { decision->reason = "THRESHOLD"; return 0; }
    if (second > -1 && best - second < margin) { decision->reason = "MARGIN"; return 0; }
    decision->person_id = winner->person_id; memcpy(decision->alias, winner->alias, sizeof(decision->alias)); decision->reason = "MATCH";
    return 0;
}

void fr_identity_filter_init(struct fr_identity_filter *filter)
{
    if (filter) memset(filter, 0, sizeof(*filter));
}

static unsigned int count_id(const struct fr_identity_filter *filter, uint32_t id)
{
    unsigned int count = 0;
    for (size_t i = 0; i < filter->used; ++i) if (filter->history[i] == id) ++count;
    return count;
}

uint32_t fr_identity_filter_update(struct fr_identity_filter *filter, uint32_t raw_id)
{
    if (!filter) return 0;
    if (raw_id == 0) {
        if (++filter->unknown_streak >= FR_IDENTITY_MISSES) { filter->stable_id = 0; filter->used = 0; filter->next = 0; }
        return filter->stable_id;
    }
    filter->unknown_streak = 0;
    filter->history[filter->next] = raw_id;
    filter->next = (filter->next + 1U) % FR_IDENTITY_WINDOW;
    if (filter->used < FR_IDENTITY_WINDOW) ++filter->used;
    if (filter->stable_id == 0 && count_id(filter, raw_id) >= FR_IDENTITY_CONFIRM) filter->stable_id = raw_id;
    else if (filter->stable_id != raw_id && count_id(filter, raw_id) >= FR_IDENTITY_SWITCH) filter->stable_id = raw_id;
    return filter->stable_id;
}
