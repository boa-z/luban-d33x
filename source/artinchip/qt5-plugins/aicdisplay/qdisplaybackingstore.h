/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYBACKINGSTORE_H
#define QDISPLAYBACKINGSTORE_H

#include <qpa/qplatformbackingstore.h>
#include <QImage>

class QDisplayScreen;
class HwPaintEngine;
class AicPaintDevice;

class QDisplayBackingStore : public QPlatformBackingStore
{
public:
    QDisplayBackingStore(QWindow *window, QDisplayScreen *screen);
    ~QDisplayBackingStore();

    QPaintDevice *paintDevice() override;
    void beginPaint(const QRegion &region) override;
    void flush(QWindow *window, const QRegion &region, const QPoint &offset) override;
    void resize(const QSize &size, const QRegion &staticContents) override;

    const QImage &image() const { return m_image; }
    int dmaHeapFd() const { return m_dmaHeapFd; }

private:
    void flushWithCpu(const QRegion &region, const QPoint &offset);
    void fallbackToCpu(const QSize &size);
    // QT5_QDISPLAY_DUMP=1: write this buffer to /tmp as a PNG when
    // /tmp/qdisp.request shows up, for comparing frames off the panel.
    void dumpFrame(const QRegion &region);

    QDisplayScreen *m_screen;
    QImage m_image;

    // DMA-BUF backing store state shared by all paths
    int m_dmaHeapFd;
    int m_imageDmaFd;
    unsigned char *m_imageData;
    int m_imageDataSize;
    int m_dirtyMode;

    int m_paintGeneration = -1;
    int m_lastFlushedGeneration = -1;
    bool m_paintFullWindow = false;

    // Compiled-in hardware engine (ArtVG or GE2D, see hwpaintengine.h);
    // nullptr when the CPU raster path is active.
    HwPaintEngine *m_hw;
    AicPaintDevice *m_paintDevice;
};

#endif // QDISPLAYBACKINGSTORE_H
