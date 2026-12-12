/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef ARTVGENGINE_H
#define ARTVGENGINE_H

#include "../hwpaintengine.h"
#include "../../qdisplay_util.h"  // QDISP_PERF_ENABLE, before the members below

struct artvg;
class ArtVGPaintEngine;

// ArtVG hardware paint engine (SoCs with the ArtVG vector graphics
// engine; they have no GE2D hardware).
class ArtvgEngine : public HwPaintEngine
{
public:
    ArtvgEngine() = default;
    ~ArtvgEngine() override;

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
    struct artvg *m_vg = nullptr;
    ArtVGPaintEngine *m_engine = nullptr;
    unsigned int m_imagePhy = 0;  // backing store dma-buf phy (MPP_PHY_ADDR)
    bool m_imagePhyOk = false;

#ifdef QDISP_PERF_ENABLE
    void perfFrame(int64_t waitNs, int64_t submitNs);
    void traceFrame(int64_t waitNs, int64_t submitNs);

    int64_t m_perfLastNs = 0;      // entry time of the previous flush
    int64_t m_perfWindowNs = 0;    // start of the current report window
    int64_t m_perfIntervalNs = 0;  // present-to-present, summed
    int64_t m_perfIntervalMaxNs = 0;
    int64_t m_perfWaitNs = 0;      // blocked on the previous present
    int64_t m_perfSubmitNs = 0;    // recording the copy of the backing
                                   // store, then running that copy and the
                                   // paint commands to completion
    int m_perfFrames = 0;
    int m_traceSeq = 0;            // frame number in the per-frame trace
#endif
};

#endif // ARTVGENGINE_H
