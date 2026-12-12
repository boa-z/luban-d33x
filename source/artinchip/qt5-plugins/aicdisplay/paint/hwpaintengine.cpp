/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "hwpaintengine.h"

#if defined(AIC_DISPLAY_ARTVG)
#include "artvg/artvgengine.h"

HwPaintEngine *createHwPaintEngine()
{
    return new ArtvgEngine;
}
#elif defined(AIC_DISPLAY_GE2D)
#include "ge2d/ge2dengine.h"

HwPaintEngine *createHwPaintEngine()
{
    return new Ge2dEngine;
}
#else
/* No hardware engine compiled in: the backing store sees no engine and
 * runs its CPU raster path. */
HwPaintEngine *createHwPaintEngine()
{
    return nullptr;
}
#endif
