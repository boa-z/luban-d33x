/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "displaybackend.h"

#ifdef AIC_DISPLAY_BACKEND_FB
#include "fb/fbbackend.h"
#elif defined(AIC_DISPLAY_BACKEND_MPP_DISP)
#include "mpp_disp/mpp_disp_backend.h"
#else
#include "drm/drmbackend.h"
#endif

// The backend is a build-time choice: AIC_DISPLAY_BACKEND=drm|mpp_disp|fb
// is passed from the package to qmake and selects exactly one
// implementation below (see aicdisplay.pro).
DisplayBackend *createDisplayBackend()
{
#ifdef AIC_DISPLAY_BACKEND_FB
    return new FbBackend;
#elif defined(AIC_DISPLAY_BACKEND_MPP_DISP)
    return new MppDispBackend;
#else
    return new DrmBackend;
#endif
}
