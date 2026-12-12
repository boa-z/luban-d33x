/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "qdisplaybackingstore.h"
#include "qdisplayscreen.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"
#include "paint/hwpaintengine.h"
#include "paint/aicpaintdevice.h"
#include <QPainter>
#include <QWindow>
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <unistd.h>

#include <dma_allocator.h>

// The request file's existence is the request, deleting it is the
// acknowledgement, and the flush that writes the dump does both.
static const char *kDumpRequest = "/tmp/qdisp.request";

static bool dumpRequested()
{
    if (access(kDumpRequest, F_OK) != 0)
        return false;
    unlink(kDumpRequest);
    return true;
}

QDisplayBackingStore::QDisplayBackingStore(QWindow *window, QDisplayScreen *screen)
    : QPlatformBackingStore(window)
    , m_screen(screen)
    , m_dmaHeapFd(-1)
    , m_imageDmaFd(-1)
    , m_imageData(nullptr)
    , m_imageDataSize(0)
    , m_dirtyMode(0)
    , m_hw(nullptr)
    , m_paintDevice(nullptr)
{
    QByteArray env;

    env = qgetenv("QT5_QDISPLAY_DIRTY_MODE");
    if (env == "1")
        m_dirtyMode = 1;

    m_dmaHeapFd = dmabuf_device_open();
    if (m_dmaHeapFd < 0) {
        qWarning("QDisplayBackingStore: dmabuf_device_open failed, "
                 "hardware paint disabled");
        return;
    }

    // DPI used by the paint device metrics
    int dpm = qRound(m_screen->physicalSize().width() > 0
                     ? m_screen->geometry().width() * 1000.0
                       / m_screen->physicalSize().width()
                     : 100 * 39.37);

    if (qdisplay_cpu_raster_mode()) {
        // CPU raster path, no hardware engine
        dmabuf_device_close(m_dmaHeapFd);
        m_dmaHeapFd = -1;
        return;
    }

    // The compiled-in engine (ArtVG or GE2D) is the only engine-specific
    // step in this class; everything below works with the interface.
    // No engine is returned when the build has neither (CPU raster only).
    m_hw = createHwPaintEngine();
    if (!m_hw) {
        dmabuf_device_close(m_dmaHeapFd);
        m_dmaHeapFd = -1;
        return;
    }
    if (!m_hw->init()) {
        // Hardware init failed: fall back to CPU raster
        m_hw->shutdown();
        delete m_hw;
        m_hw = nullptr;
        dmabuf_device_close(m_dmaHeapFd);
        m_dmaHeapFd = -1;
        return;
    }

    m_paintDevice = new AicPaintDevice(m_hw->paintEngine(),
                                        m_screen->geometry().width(),
                                        m_screen->geometry().height(),
                                        m_screen->depth(), dpm);
}

QDisplayBackingStore::~QDisplayBackingStore()
{
    if (m_imageDmaFd >= 0) {
        if (m_hw)
            m_hw->detachBackingStore(m_imageDmaFd);
        dmabuf_munmap(m_imageData, m_imageDataSize);
        dmabuf_free(m_imageDmaFd);
    }
    if (m_hw) {
        m_hw->shutdown();
        delete m_hw;
        m_hw = nullptr;
    }
    if (m_dmaHeapFd >= 0) {
        dmabuf_device_close(m_dmaHeapFd);
        m_dmaHeapFd = -1;
    }
    delete m_paintDevice;
}

void QDisplayBackingStore::beginPaint(const QRegion &region)
{
    m_paintGeneration = m_screen->rotationGeneration();
    // "Complete" is relative to the canvas being presented, not the screen:
    // this also lets non-fullscreen windows pass the first-frame check.
    m_paintFullWindow = !m_image.isNull()
          && region.contains(QRect(QPoint(0, 0), m_image.size()));

    if (m_hw)
        m_hw->setDirtyRegion(region);
    QPlatformBackingStore::beginPaint(region);
}

QPaintDevice *QDisplayBackingStore::paintDevice()
{
    if (m_hw && m_paintDevice && m_imageDmaFd >= 0)
        return m_paintDevice;
    return &m_image;  // CPU raster
}

void QDisplayBackingStore::resize(const QSize &size, const QRegion &staticContents)
{
    Q_UNUSED(staticContents)

    // The resized canvas has no valid predecessor: the next frame is
    // treated as the first frame of its generation and must be complete.
    m_lastFlushedGeneration = -1;
    m_paintGeneration = -1;
    m_paintFullWindow = false;

    QSize clamped = size;
    QSize screenSize = m_screen->geometry().size();

    if (clamped.width() > screenSize.width())
        clamped.setWidth(screenSize.width());
    if (clamped.height() > screenSize.height())
        clamped.setHeight(screenSize.height());

    if (m_image.size() == clamped)
        return;

    if (m_hw) {
        int stride;
        int imageSize;
        unsigned char *newData;
        int newFd;

        // Free previous DMA-BUF image
        if (m_imageDmaFd >= 0) {
            m_hw->detachBackingStore(m_imageDmaFd);
            dmabuf_munmap(m_imageData, m_imageDataSize);
            dmabuf_free(m_imageDmaFd);
            m_imageDmaFd = -1;
            m_imageData = nullptr;
            m_image = QImage();  // detach from freed DMA-BUF
        }

        // Hardware requires 8-byte aligned stride
        stride = (clamped.width() * 4 + 7) & ~7;
        imageSize = stride * clamped.height();
        newFd = dmabuf_alloc(m_dmaHeapFd, imageSize);
        if (newFd < 0) {
            qWarning("QDisplayBackingStore: dmabuf_alloc failed, falling back to CPU");
            qdisplay_debug("QDisplayBackingStore: resize hardware fallback, size=%dx%d stride=%d",
                         clamped.width(), clamped.height(), stride);
            fallbackToCpu(clamped);
            return;
        }

        newData = dmabuf_mmap(newFd, imageSize);
        if (!newData) {
            qWarning("QDisplayBackingStore: dmabuf_mmap failed, falling back to CPU");
            dmabuf_free(newFd);
            fallbackToCpu(clamped);
            return;
        }

        m_imageDmaFd = newFd;
        m_imageData = newData;
        m_imageDataSize = imageSize;
        m_image = QImage(m_imageData, clamped.width(), clamped.height(),
                         stride, m_screen->format());

        // Re-init paint engine with new DMA-BUF destination
        if (!m_hw->reinitForBackingStore(m_dmaHeapFd, m_imageDmaFd,
                                         m_imageData, stride, clamped,
                                         m_screen->format())) {
            fallbackToCpu(clamped);
            return;
        }
    } else {
        m_image = QImage(clamped, m_screen->format());
    }
    m_image.fill(Qt::black);

    if (m_paintDevice)
        m_paintDevice->setMetrics(clamped.width(), clamped.height(),
                                  m_screen->depth());
}

void QDisplayBackingStore::flush(QWindow *window,
                                 const QRegion &region,
                                 const QPoint &offset)
{
    if (region.isEmpty() || m_image.isNull())
        return;

    const int gen = m_screen->rotationGeneration();
    const QSize screenSize = m_screen->geometry().size();

     // Stale generation: this paint began before a rotation. Drop it.
    if (m_paintGeneration < 0 || m_paintGeneration != gen) {
        qWarning("aicdisplay: drop stale frame gen=%d current=%d",
                 m_paintGeneration, gen);
        if (m_hw)
            m_hw->setDirtyRegion(QRegion());
        if (window)
            window->requestUpdate();
        return;
    }

    // The first frame of a new generation must repaint the whole
    // canvas; a partial repaint would be presented incomplete.
    if (m_paintGeneration != m_lastFlushedGeneration && !m_paintFullWindow) {
        qWarning("aicdisplay: drop partial first frame gen=%d", gen);
        if (m_hw)
            m_hw->setDirtyRegion(QRegion());
        if (window)
            window->requestUpdate();
        return;
    }

    // The backing store must already be resized to the new geometry.
    // Product windows are full-screen, so the window size must match the screen geometry.
    const bool fullScreen = window &&
            (window->windowState() & Qt::WindowFullScreen);
    const QSize expected = fullScreen ? screenSize
                                      : (window ? window->size() : m_image.size());
    if (m_image.size() != expected) {
        qWarning("aicdisplay: drop size-mismatch frame image=%dx%d "
                 "expected=%dx%d gen=%d",
                 m_image.width(), m_image.height(),
                 expected.width(), expected.height(), gen);
        if (m_hw)
            m_hw->setDirtyRegion(QRegion());
        if (window)
            window->requestUpdate();
        return;
    }

    // Remember the last generation accepted for presentation. The first
    // frame of a new generation must cover the whole canvas (check 2 above).
    m_lastFlushedGeneration = gen;

    if (m_hw && m_imageDmaFd >= 0) {
        m_hw->flush(m_screen, m_image, m_imageDmaFd, region, offset,
                    m_dirtyMode);
    } else {
        flushWithCpu(region, offset);
    }

    if (qdisplay_dump_enabled() && dumpRequested())
        dumpFrame(region);

    if (m_hw)
        m_hw->setDirtyRegion(QRegion());
}

void QDisplayBackingStore::dumpFrame(const QRegion &region)
{
    static int seq = 0;

    if (m_image.isNull())
        return;

    if (m_imageDmaFd >= 0)
        dmabuf_sync(m_imageDmaFd, CACHE_FLUSH);

    const QString path = QStringLiteral("/tmp/qdisp-%1.png")
                             .arg(seq++, 4, 10, QLatin1Char('0'));
    const bool ok = m_image.save(path);
    const QRect r = region.boundingRect();
    qWarning("QDisplayBackingStore: %s (%s) dirty=(%d,%d %dx%d) rects=%d",
             qPrintable(path), ok ? "written" : "failed",
             r.x(), r.y(), r.width(), r.height(), region.rectCount());
}

void QDisplayBackingStore::fallbackToCpu(const QSize &size)
{
    // Release the hardware engine and degrade to the pure CPU path
    if (m_hw) {
        m_hw->shutdown();
        delete m_hw;
        m_hw = nullptr;
    }
    m_image = QImage(size, m_screen->format());
    m_image.fill(Qt::black);
}

void QDisplayBackingStore::flushWithCpu(const QRegion &region,
                                        const QPoint &offset)
{
    // About to write the screen's back buffer, which the display was
    // scanning out until the previous frame's swap took effect at vblank.
    // The frame has already been composed in the backing store, so this
    // wait no longer holds any painting up.
    m_screen->waitBackBufferReady();

    void *backMap = m_screen->currentBuffer();
    if (!backMap)
        return;

    QImage backImage(static_cast<uchar *>(backMap),
                     m_screen->bufferSize().width(),
                     m_screen->bufferSize().height(),
                     m_screen->currentPitch(), m_screen->format());

    QPainter painter(&backImage);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    const int degrees = m_screen->rotationDegrees();
    if (degrees != 0) {
        // Rotated CPU path: rotate each piece around its own center and
        // drop it at the mapped physical position; for right angles this
        // equals rotating the whole frame and cutting the rect out, and
        // QImage::transformed() takes the lossless fast path at 90 steps.
        const QSize logicalSize = m_screen->geometry().size();
        if (m_screen->bufferCount() == 1) {
            for (const QRect &rect : region.rects()) {
                const QRect d = qdisplay_rotate_rect(degrees,
                                                    rect.translated(offset),
                                                    logicalSize);
                const QImage piece = m_image.copy(rect).transformed(
                    QTransform().rotate(degrees));
                painter.drawImage(d.x(), d.y(), piece);
            }
        } else {
            Q_UNUSED(region)
            painter.drawImage(0, 0, m_image.transformed(
                                  QTransform().rotate(degrees)));
        }
    } else if (m_screen->bufferCount() == 1) {
        for (const QRect &rect : region.rects())
            painter.drawImage(rect.translated(offset), m_image, rect);
    } else {
        Q_UNUSED(region)
        painter.drawImage(offset, m_image);
    }
    painter.end();

    m_screen->swapBuffers();
}
