/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "artvgengine.h"
#include "artvgpaintengine.h"
#include "qdisplayscreen.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"

#include <QDebug>

#include <artvg.h>
#include <dma_allocator.h>

ArtvgEngine::~ArtvgEngine() = default;

bool ArtvgEngine::init()
{
    m_vg = artvg_create();
    if (!m_vg) {
        qWarning("QDisplayBackingStore: artvg_create failed, ArtVG disabled");
        return false;
    }
    m_engine = new ArtVGPaintEngine;
    return true;
}

void ArtvgEngine::shutdown()
{
    // The paint engine owns projective LUTs allocated from this vg
    // context; destroy it while the context is still alive, or the
    // frees would run against a destroyed context. Drain the hardware
    // first: the last submitted batch may still be sampling those LUTs.
    if (m_vg)
        artvg_wait_finish(m_vg);

    delete m_engine;
    m_engine = nullptr;
    if (m_vg) {
        artvg_destroy(m_vg);
        m_vg = nullptr;
    }
}

QPaintEngine *ArtvgEngine::paintEngine() const
{
    return m_engine;
}

void ArtvgEngine::setDirtyRegion(const QRegion &region)
{
    if (m_engine)
        m_engine->setDirtyRegion(region);
}

bool ArtvgEngine::reinitForBackingStore(int dmaHeapFd, int imageFd,
                                        uchar *data, int stride,
                                        const QSize &size,
                                        QImage::Format format)
{
    Q_UNUSED(dmaHeapFd)
    m_engine->init(m_vg, data, stride, size, format, imageFd);
    // Resolve the backing store physical address once: the fd is owned by
    // the backing store and stable for the whole session, so the phy can
    // be cached (screen buffers rotate per frame instead and stay
    // resolved per flush, see flush()).
    m_imagePhyOk = qdisplay_dma_buf_phy(imageFd, &m_imagePhy);
    if (!m_imagePhyOk) {
        qWarning("QDisplayBackingStore: ArtVG phy address resolution "
                 "failed, falling back to CPU");
    }
    return m_imagePhyOk;
}

void ArtvgEngine::detachBackingStore(int imageFd)
{
    // Nothing to release: buffers are addressed by MPP_PHY_ADDR, no
    // lib-side fd table entry to remove. The fd is kept only for the
    // cache sync performed in flush().
    Q_UNUSED(imageFd)
}

void ArtvgEngine::flush(QDisplayScreen *screen, const QImage &image,
                        int imageFd, const QRegion &region,
                        const QPoint &offset, int dirtyMode)
{
    int backFd;
    struct mpp_buf src = {};
    struct mpp_buf dst = {};
    artvg_ctrl_t ctrl = {};
    artvg_blit_ctl_t blitCtl = {};
    int64_t waitNs = 0;
    int64_t submitNs = 0;
    QDispPerf waitScope(&waitNs);

    // No destination sync here: the CPU's own pixels reach memory where
    // they are painted, and the hardware's are already in memory. Making
    // them visible to the CPU is the reader's business -- see
    // QDisplayBackingStore::dumpFrame(), the one place that reads this
    // buffer back.

    // Source: backing store DMA-BUF (phy resolved once in
    // reinitForBackingStore, MPP_PHY_ADDR mode)
    src.buf_type = MPP_PHY_ADDR;
    src.phy_addr[0] = m_imagePhy;
    src.fd[0] = imageFd;
    src.stride[0] = image.bytesPerLine();
    src.size.width = image.width();
    src.size.height = image.height();
    src.format = mpp_format_from_qimage(image.format());

    // Destination: both backends carry the physical address. DRM exports
    // the current back buffer as a dma-buf (rotates per swap, so the phy
    // is resolved every flush); fbdev reports fix.smem_start directly.
    backFd = screen->currentDmaFd();
    if (backFd >= 0) {
        unsigned int backPhy = 0;
        if (!qdisplay_dma_buf_phy(backFd, &backPhy)) {
            qWarning("QDisplayBackingStore: ArtVG screen phy address "
                     "resolution failed, skipping flush");
            return;
        }
        dst.buf_type = MPP_PHY_ADDR;
        dst.phy_addr[0] = backPhy;
        dst.fd[0] = backFd;
    } else {
        uint32_t backPhy = screen->currentPhyAddr();
        if (!backPhy)
            return;
        dst.buf_type = MPP_PHY_ADDR;
        dst.phy_addr[0] = backPhy;
    }
    dst.stride[0] = screen->currentPitch();
    dst.size.width = screen->bufferSize().width();
    dst.size.height = screen->bufferSize().height();
    dst.format = mpp_format_from_qimage(screen->format());

    // The dst crop is the dirty rect rotated from Qt logical (backing
    // store) coordinates onto the physical buffer. artvg_blit checks
    // that the dst crop is the src crop rotated: same size at 0/180,
    // width and height exchanged at 90/270. The src side always stays
    // in backing store coordinates.
    const int degrees = screen->rotationDegrees();
    const QSize logicalSize = screen->geometry().size();
    blitCtl.rotate = (artvg_rotate_t)(degrees / 90);

    src.crop_en = 1;
    dst.crop_en = 1;
    auto blitRect = [&](const QRect &r) {
        src.crop = {r.x(), r.y(), r.width(), r.height()};
        const QRect d = qdisplay_rotate_rect(degrees,
                                            r.translated(offset),
                                            logicalSize);
        dst.crop = {d.x(), d.y(), d.width(), d.height()};
        if (artvg_blit(m_vg, &src, &dst, NULL, &ctrl, &blitCtl)
            != ARTVG_SUCCESS)
            qWarning("flushWithArtvg: blit failed at (%d,%d %dx%d)",
                     d.x(), d.y(), d.width(), d.height());
    };
    // About to write the screen's back buffer, which the display was
    // scanning out until the previous frame's swap took effect at vblank.
    // Waiting here rather than in swapBuffers() keeps the wait off the
    // paint that produced this frame: it has already run by now.
    screen->waitBackBufferReady();
    waitScope.stop();
    // Recording the copy below costs microseconds; where it *executes* is
    // inside the submit stretch, with the paint commands, and the two are
    // not separable without per-command timing from the library.
    QDispPerf submitScope(&submitNs);

    if (screen->bufferCount() == 1) {
        if (dirtyMode == 1) {
            // Single buffer: one blit covering bounding rect
            QRect r = region.boundingRect();
            qdisplay_debug("flushWithArtvg: bbox=(%d,%d %dx%d) offset=(%d,%d) rects=%d",
                         r.x(), r.y(), r.width(), r.height(),
                         offset.x(), offset.y(), region.rectCount());
            blitRect(r);
        } else {
            // Single buffer: copy each dirty rect individually
            qdisplay_debug("flushWithArtvg: dirtyMode=0 rects=%d offset=(%d,%d)",
                         region.rectCount(), offset.x(), offset.y());
            for (const QRect &r : region.rects())
                blitRect(r);
        }
    } else {
        // Double buffer: copy the entire backing store
        qdisplay_debug("flushWithArtvg: full copy offset=(%d,%d) size=%dx%d",
                     offset.x(), offset.y(), image.width(), image.height());
        blitRect(QRect(offset, image.size()));
    }

    // Submit the copy above and the paint commands, wait for completion.
    artvg_flush(m_vg);
    artvg_wait_finish(m_vg);
    submitScope.stop();

    screen->swapBuffers();

    QDISP_PERF(perfFrame(waitNs, submitNs));
    QDISP_PERF(if (qdisp_perf_trace() > 0)
                      traceFrame(waitNs, submitNs));
}

#ifdef QDISP_PERF_ENABLE

void ArtvgEngine::traceFrame(int64_t waitNs, int64_t submitNs)
{
    if (!m_engine)
        return;

    const ArtVGPaintEngine::FrameTrace t = m_engine->takeFrameTrace();

    if (t.lines.isEmpty())
        return;

    const double ms = 1e6;
    const int64_t present = waitNs + submitNs;

    m_traceSeq++;
    qDebug("[VG] ==== frame %d: %d tasks (%d hw / %d cpu) ====",
           m_traceSeq, t.hwOps + t.cpuOps, t.hwOps, t.cpuOps);
    for (const QByteArray &line : t.lines)
        qDebug().noquote() << line;
    // hw/build/cpu are per-task figures, present the whole frame; the four
    // add up without overlapping, but hw is measured per task -- see the
    // note.
    qDebug("[VG]   sum: hw %.2f  build %.2f  cpu %.2f  present %.2f  => %.2f ms"
           "   (drained per task)",
           t.hwNs / ms, t.buildNs / ms, t.cpuNs / ms, present / ms,
           (t.hwNs + t.buildNs + t.cpuNs + present) / ms);
}

void ArtvgEngine::perfFrame(int64_t waitNs, int64_t submitNs)
{
    const int64_t now = qdisp_now_ns();

    const int64_t interval = m_perfLastNs ? now - m_perfLastNs : 0;
    if (interval > m_perfIntervalMaxNs)
        m_perfIntervalMaxNs = interval;
    m_perfIntervalNs += interval;
    m_perfLastNs = now;
    m_perfWaitNs += waitNs;
    m_perfSubmitNs += submitNs;
    m_perfFrames++;

    if (m_perfWindowNs == 0) {
        m_perfWindowNs = now;
        return;
    }
    const int64_t window = now - m_perfWindowNs;
    if (window < 1000000000)
        return;
    m_perfWindowNs = now;

    const double frames = m_perfFrames;
    const double ms = 1e6;
    const auto c = m_engine ? m_engine->drainPerfCounters()
                            : ArtVGPaintEngine::PerfCounters();

    qDebug("[VG] %.1f f/s  frame avg %.1f max %.1f ms",
           m_perfFrames * 1e9 / window,
           m_perfIntervalNs / ms / frames,
           m_perfIntervalMaxNs / ms);
    // hw-drain is the hardware's own execution time as the per-task trace
    // saw it, which is why it is not part of cpu-raster below.
    qDebug("[VG]   present: wait %.1f  submit %.1f ms/frame"
           " | hw-drain %.1f (per-task trace)",
           m_perfWaitNs / ms / frames, m_perfSubmitNs / ms / frames,
           c.hwDrainNs / ms / frames);
    // The frame interval is quantized by the repaint driver; these are not.
    qDebug("[VG]   paint:   draw %.1f  flush %.1f  cpuflush %.3f ms/frame"
           "  (%d syncs, %.1f us each, %.1f MB/s)",
           c.drawNs / ms / frames, c.flushNs / ms / frames,
           c.cpuFlushNs / ms / frames, c.cpuFlushCalls,
           c.cpuFlushCalls ? c.cpuFlushNs / 1e3 / c.cpuFlushCalls : 0.0,
           c.cpuFlushBytes * 1e9 / window / 1e6);
    // What was left for the whole-buffer call sites to cover, against the
    // syncs made right where a CPU fallback painted. The first number is
    // the one to watch: it should stay at zero.
    qDebug("[VG]   of it:   leftover %d syncs  %.3f ms/frame  %.1f MB/s"
           " | after a paint %d syncs  %.3f ms/frame",
           c.leftoverCalls, c.leftoverNs / ms / frames,
           c.leftoverBytes * 1e9 / window / 1e6,
           c.cpuFlushCalls - c.leftoverCalls,
           (c.cpuFlushNs - c.leftoverNs) / ms / frames);
    // Only the ops that reached the queue: a draw-time fallback never
    // enters it and is counted on the line below instead.
    qDebug("[VG]   queued:  hw %d cpu %d | cpu-raster %.1f (sync %.1f) ms/frame | lut %d builds %.2f ms/s",
           c.hwOps, c.cpuOps, c.cpuNs / ms / frames, c.syncNs / ms / frames,
           c.lutCount, c.lutNs / ms);
    // crossing has no finite mapping at all, so the CPU is its only
    // correct path; vanishing-line passed that check, which makes it the
    // potentially avoidable category.
    qDebug("[VG]   fallback: crossing %d, vanishing-line %d, lut-alloc %d, call %d",
           c.crossOps, c.lutReject, c.lutFail, c.lutCallFail);
    qDebug("[VG]   draw-time raster: %d ops  %.1f ms/frame",
           c.drawFallbackOps, c.drawFallbackNs / ms / frames);

    m_perfFrames = 0;
    m_perfIntervalNs = 0;
    m_perfIntervalMaxNs = 0;
    m_perfWaitNs = 0;
    m_perfSubmitNs = 0;
}
#endif // QDISP_PERF_ENABLE
