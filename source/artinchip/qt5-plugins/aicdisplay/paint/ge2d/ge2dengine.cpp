/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "ge2dengine.h"
#include "ge2dpaintengine.h"
#include "qdisplayscreen.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"

#include <QDebug>

#include <mpp_ge.h>
#include <dma_allocator.h>

Ge2dEngine::~Ge2dEngine() = default;

bool Ge2dEngine::init()
{
    m_ge = mpp_ge_open();
    if (!m_ge) {
        qWarning("QDisplayBackingStore: mpp_ge_open failed, GE2D disabled");
        return false;
    }
    m_engine = new Ge2dPaintEngine;
    return true;
}

void Ge2dEngine::shutdown()
{
    if (m_ge) {
        mpp_ge_close(m_ge);
        m_ge = nullptr;
    }
    delete m_engine;
    m_engine = nullptr;
}

QPaintEngine *Ge2dEngine::paintEngine() const
{
    return m_engine;
}

void Ge2dEngine::setDirtyRegion(const QRegion &region)
{
    if (m_engine)
        m_engine->setDirtyRegion(region);
}

bool Ge2dEngine::reinitForBackingStore(int dmaHeapFd, int imageFd,
                                       uchar *data, int stride,
                                       const QSize &size,
                                       QImage::Format format)
{
    m_engine->init(m_ge, dmaHeapFd, data, stride, size, format, imageFd);
    return true;
}

void Ge2dEngine::detachBackingStore(int imageFd)
{
    Q_UNUSED(imageFd)
    // GE2D blit targets are fetched lazily per flush via the screen's
    // backend interface (bufferDmaFd()/bufferPhyAddr()); no fd is
    // pinned on the backing store.
}

void Ge2dEngine::flush(QDisplayScreen *screen, const QImage &image,
                       int imageFd, const QRegion &region,
                       const QPoint &offset, int dirtyMode)
{
    int backFd;
    struct ge_bitblt blt;

    // Flush CPU cache before GE2D reads the backing store DMA-BUF.
    // paintFallback writes via CPU (mmap), which may not be visible to
    // the GE2D hardware without explicit cache maintenance.
    if (imageFd >= 0) {
        const uchar *data = image.constBits();
        dmabuf_sync_range(imageFd, const_cast<uchar *>(data),
                          image.bytesPerLine() * image.height(), CACHE_FLUSH);
    }

    memset(&blt, 0, sizeof(blt));

    // Source
    blt.src_buf.buf_type = MPP_DMA_BUF_FD;
    blt.src_buf.fd[0] = imageFd;
    blt.src_buf.stride[0] = image.bytesPerLine();
    blt.src_buf.size.width = image.width();
    blt.src_buf.size.height = image.height();
    blt.src_buf.format = mpp_format_from_qimage(image.format());

    // Destination: DRM targets a dmabuf fd, fbdev the physical
    // framebuffer address (fix.smem_start)
    backFd = screen->currentDmaFd();
    if (backFd >= 0) {
        blt.dst_buf.buf_type = MPP_DMA_BUF_FD;
        blt.dst_buf.fd[0] = backFd;
    } else {
        uint32_t backPhy = screen->currentPhyAddr();
        if (!backPhy)
            return;
        blt.dst_buf.buf_type = MPP_PHY_ADDR;
        blt.dst_buf.phy_addr[0] = backPhy;
    }
    blt.dst_buf.stride[0] = screen->currentPitch();
    blt.dst_buf.size.width = screen->bufferSize().width();
    blt.dst_buf.size.height = screen->bufferSize().height();
    blt.dst_buf.format = mpp_format_from_qimage(screen->format());

    // Rotation: ge_ctrl.flags carry the angle (MPP_ROTATION_* in
    // mpp_types.h). The dst crop of every blit below is the dirty rect
    // mapped from Qt logical coordinates onto the physical buffer, so
    // at 90/270 its width and height are exchanged like the driver
    // expects for a rotated blit.
    static const unsigned int rotationFlags[] = {
        MPP_ROTATION_0, MPP_ROTATION_90, MPP_ROTATION_180, MPP_ROTATION_270,
    };
    const int degrees = screen->rotationDegrees();
    const QSize logicalSize = screen->geometry().size();
    blt.ctrl.flags |= rotationFlags[degrees / 90];

    auto blitRect = [&](const QRect &r) {
        blt.src_buf.crop_en = 1;
        blt.src_buf.crop = {r.x(), r.y(), r.width(), r.height()};
        blt.dst_buf.crop_en = 1;
        const QRect d = qdisplay_rotate_rect(degrees, r.translated(offset),
                                            logicalSize);
        blt.dst_buf.crop = {d.x(), d.y(), d.width(), d.height()};
        mpp_ge_bitblt(m_ge, &blt);
        mpp_ge_emit(m_ge);
        mpp_ge_sync(m_ge);
    };
    // About to write the screen's back buffer, which the display was
    // scanning out until the previous frame's swap took effect at vblank.
    // Waiting here rather than in swapBuffers() keeps the wait off the
    // paint that produced this frame: it has already run by now.
    screen->waitBackBufferReady();

    if (screen->bufferCount() == 1) {
        if (dirtyMode == 1) {
            // Single buffer: one blit covering bounding rect
            QRect r = region.boundingRect();
            qdisplay_debug("flushWithGe2d: bbox=(%d,%d %dx%d) offset=(%d,%d) rects=%d",
                         r.x(), r.y(), r.width(), r.height(),
                         offset.x(), offset.y(), region.rectCount());
            blitRect(r);
        } else {
            // Single buffer: copy each dirty rect individually
            qdisplay_debug("flushWithGe2d: dirtyMode=0 rects=%d offset=(%d,%d)",
                         region.rectCount(), offset.x(), offset.y());
            for (const QRect &r : region.rects()) {
                qdisplay_debug("flushWithGe2d rect: (%d,%d %dx%d)",
                             r.x(), r.y(), r.width(), r.height());
                blitRect(r);
            }
        }
    } else {
        Q_UNUSED(region)
        // Double buffer: copy entire backing store
        qdisplay_debug("flushWithGe2d: full copy offset=(%d,%d) size=%dx%d",
                     offset.x(), offset.y(), image.width(), image.height());
        if (degrees != 0) {
            // Rotated full-frame copy: crop covers the physical buffer
            // (width/height exchanged at 90/270).
            const QRect d = qdisplay_rotate_rect(degrees,
                                                QRect(offset, image.size()),
                                                logicalSize);
            blt.dst_buf.crop_en = 1;
            blt.dst_buf.crop = {d.x(), d.y(), d.width(), d.height()};
        } else {
            blt.dst_buf.crop_en = offset.x() != 0 || offset.y() != 0;
            if (blt.dst_buf.crop_en) {
                blt.dst_buf.crop = {offset.x(), offset.y(),
                                    image.width(), image.height()};
            }
        }
        mpp_ge_bitblt(m_ge, &blt);
        mpp_ge_emit(m_ge);
        mpp_ge_sync(m_ge);
    }

    screen->swapBuffers();
}
