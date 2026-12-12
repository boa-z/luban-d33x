/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef HWPAINTENGINE_H
#define HWPAINTENGINE_H

#include <QRegion>
#include <QImage>

class QPaintEngine;
class QDisplayScreen;

// Abstract base of the hardware paint engines. ArtVG and GE2D are
// mutually exclusive in hardware, so exactly one implementation is
// compiled in and created by createHwPaintEngine(); QDisplayBackingStore
// works with this interface only, the engine choice is a single point.
class HwPaintEngine
{
public:
    virtual ~HwPaintEngine() = default;

    // Opens the hardware and creates the QPaintEngine; must be called
    // once before anything else. Returns false on failure, in which
    // case the caller falls back to CPU raster.
    virtual bool init() = 0;

    // Closes the hardware and releases everything acquired by init()
    // or reinitForBackingStore(). Idempotent.
    virtual void shutdown() = 0;

    virtual QPaintEngine *paintEngine() const = 0;
    virtual void setDirtyRegion(const QRegion &region) = 0;

    // Rebinds the engine to the (newly allocated) backing store
    // DMA-BUF. Returns false when the buffer cannot be used, and the
    // caller falls back to CPU raster.
    virtual bool reinitForBackingStore(int dmaHeapFd, int imageFd,
                                       uchar *data, int stride,
                                       const QSize &size,
                                       QImage::Format format) = 0;

    // Called before the backing store DMA-BUF is freed, to release any
    // hardware-side reference to it.
    virtual void detachBackingStore(int imageFd) = 0;

    // Blits the backing store into the screen's current buffer and
    // swaps buffers.
    virtual void flush(QDisplayScreen *screen, const QImage &image,
                       int imageFd, const QRegion &region,
                       const QPoint &offset, int dirtyMode) = 0;
};

// Compile-time one-of: SoCs with ArtVG hardware build the ArtVG engine,
// all others the GE2D engine (see aicdisplay.pro).
HwPaintEngine *createHwPaintEngine();

#endif // HWPAINTENGINE_H
