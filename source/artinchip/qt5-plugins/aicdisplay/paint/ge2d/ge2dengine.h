/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef GE2DENGINE_H
#define GE2DENGINE_H

#include "../hwpaintengine.h"

struct mpp_ge;
class Ge2dPaintEngine;

// GE2D hardware paint engine (SoCs without ArtVG hardware).
class Ge2dEngine : public HwPaintEngine
{
public:
    Ge2dEngine() = default;
    ~Ge2dEngine() override;

    bool init() override;
    void shutdown() override;
    QPaintEngine *paintEngine() const override;
    void setDirtyRegion(const QRegion &region) override;
    bool reinitForBackingStore(int dmaHeapFd, int imageFd, uchar *data,
                               int stride, const QSize &size,
                               QImage::Format format) override;
    void detachBackingStore(int imageFd) override;
    void flush(QDisplayScreen *screen, const QImage &image, int imageFd,
               const QRegion &region, const QPoint &offset, int dirtyMode) override;

private:
    struct mpp_ge *m_ge = nullptr;
    Ge2dPaintEngine *m_engine = nullptr;
};

#endif // GE2DENGINE_H
