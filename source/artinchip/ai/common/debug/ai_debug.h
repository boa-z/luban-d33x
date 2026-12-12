// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef AI_DEBUG_H
#define AI_DEBUG_H

#include <stdlib.h>

/* Development-only switches (frame replay/capture/review, preprocessing
 * benchmarks, rate overrides, diagnostic logs) are read through
 * ai_debug_env(). They take effect only in builds configured with
 * -DAI_DEBUG=ON. Release builds ignore them and run the normal camera path. */
static inline const char *ai_debug_env(const char *name)
{
#ifdef AI_DEBUG
    return name ? getenv(name) : NULL;
#else
    (void)name;
    return NULL;
#endif
}

#endif
