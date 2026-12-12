/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef ARTVGPAINTENGINE_H
#define ARTVGPAINTENGINE_H

#include <QPaintEngine>
#include <QImage>
#include <QVector>
#include <QPainterPath>
#include <QTransform>
#include <QBrush>
#include <QGradient>
#include <QLinearGradient>
#include <functional>
#include <artvg.h>

#include "../../qdisplay_util.h"  // QDISP_PERF_ENABLE, before the members below

class ArtVGPaintEngine : public QPaintEngine
{
public:
    ArtVGPaintEngine();
    ~ArtVGPaintEngine() override;

    void init(struct artvg *vg, void *dstBuf, int dstStride, QSize dstSize,
              QImage::Format dstFormat, int dstImageFd);

    void setDirtyRegion(const QRegion &r) { m_dirtyRegion = r; }

    // Why an op ended up on the CPU. fallbackPaintOp() records it, so the
    // per-op trace can name the path the op took and the 1 Hz report can
    // count the ones worth watching. A new fallback site adds an
    // enumerator here and a name in cpuPathName() -- nothing else.
    enum class CpuPath : uint8_t {
        None,           // not a CPU op: it went to the hardware
        Tiny,           // smaller than the hardware setup would cost
        Crossing,       // quad crosses the projection plane (draw time)
        VanishingLine,  // rejected by the projective guard
        LutAlloc,       // artvg_projective_allocate() returned NULL
        ProjCall,       // artvg_projective() failed
        GradientFail,   // artvg_fill_gradient() failed
        BlitFail,       // artvg_blit() failed, or the sizes did not match
        AffineFail,     // artvg_affine() failed
        PathFail,       // path allocation, build or draw failed
        FragmentedClip, // gradient under a clip the hardware cannot express
        PathStopAlpha,  // gradient stop alpha, which a path cannot carry
    };

#ifdef QDISP_PERF_ENABLE

    struct PerfCounters {
        // An op lands in exactly one of the next two, whichever path it
        // ended up taking: a flush function may still fall back on its
        // own, and then it counts as a CPU op, not as both.
        int hwOps = 0;        // ops submitted to the hardware
        int cpuOps = 0;       // ops rasterized on the CPU instead
        CpuPath opCpuPath = CpuPath::None;  // of those, why the last one did
        int crossOps = 0;     // of those, ops whose quad crosses the plane
        int drawFallbackOps = 0;  // CPU rasterizations done at draw time
        int lutCount = 0;     // projective LUTs built
        int lutReject = 0;    // ops dropped by the vanishing-line guard
        int lutFail = 0;      // artvg_projective_allocate() returned NULL
        int lutCallFail = 0;  // artvg_projective() failed
        int64_t cpuNs = 0;      // time spent rasterizing the CPU-side ops
        int64_t lutNs = 0;      // time spent building the LUTs
        int64_t flushNs = 0;    // time spent in flushToDst, all of it
        int64_t cpuFlushNs = 0; // of which the destination cache flush
        int cpuFlushCalls = 0;   // how many syncs that took
        int64_t cpuFlushBytes = 0;  // and how many bytes they covered
        int64_t leftoverNs = 0;   // of cpuFlushNs, the ones made for pixels
        int leftoverCalls = 0;    // that no per-paint sync had covered, so
        int64_t leftoverBytes = 0;  // this is expected to stay at zero
        int64_t drawNs = 0;     // time spent recording the widget's ops
        int64_t syncNs = 0;     // of cpuNs, the part waiting for hardware
        int64_t drawFallbackNs = 0;  // and the draw-time ones
        int64_t hwDrainNs = 0;  // the per-task trace's own drains: that
                                // wait *is* the hardware's execution time,
                                // so it is kept out of syncNs

        void countCpuOp(CpuPath why)
        {
            cpuOps++;
            switch (why) {
            case CpuPath::VanishingLine: lutReject++; break;
            case CpuPath::LutAlloc:      lutFail++; break;
            case CpuPath::ProjCall:      lutCallFail++; break;
            default: break;   // the rest are covered by cpuOps alone
            }
        }
    };
    // Returns what accumulated since the previous call and resets it.
    PerfCounters drainPerfCounters();

    // The tasks of one frame, buffered so they print together -- grouped
    // by the frame that produced them -- and so nothing is written to
    // the log while that frame is being timed.
    struct FrameTrace {
        QVector<QByteArray> lines;
        int hwOps = 0;
        int cpuOps = 0;
        int64_t buildNs = 0;  // building and queueing the commands
        int64_t hwNs = 0;     // executing them (only the trace measures it)
        int64_t cpuNs = 0;    // CPU rasterizer fallbacks, whole cost
    };
    FrameTrace takeFrameTrace();

#endif // QDISP_PERF_ENABLE

    bool begin(QPaintDevice *device) override;
    bool end() override;

    void updateState(const QPaintEngineState &state) override;

    void drawPixmap(const QRectF &r, const QPixmap &pm, const QRectF &sr) override;
    void drawImage(const QRectF &r, const QImage &img, const QRectF &sr,
                   Qt::ImageConversionFlags flags = Qt::AutoColor) override;
    void drawRects(const QRectF *rects, int rectCount) override;
    void drawRects(const QRect *rects, int rectCount) override;
    void drawPath(const QPainterPath &path) override;

    void drawLines(const QLineF *lines, int lineCount) override;
    void drawLines(const QLine *lines, int lineCount) override;
    void drawPoints(const QPointF *points, int pointCount) override;
    void drawPoints(const QPoint *points, int pointCount) override;
    void drawPolygon(const QPointF *points, int pointCount,
                     PolygonDrawMode mode) override;
    void drawPolygon(const QPoint *points, int pointCount,
                     PolygonDrawMode mode) override;
    void drawTextItem(const QPointF &p, const QTextItem &ti) override;
    void drawEllipse(const QRectF &r) override;
    void drawEllipse(const QRect &r) override;

    Type type() const override { return User; }

private:
    // OpFill:     solid color rect (single-color gradient fill)
    // OpGradient: linear gradient rect
    // OpBlit:     1:1 copy, artvg_blit (no scaling, no rotation)
    // OpTransform: artvg_affine (scale/rotate/skew), or artvg_projective
    //              when the `projective` flag is set (any 3x3 homography)
    // OpPath:     QPainterPath fill, artvg_draw_path
    enum OpType { OpFill, OpGradient, OpBlit, OpTransform, OpPath };

    struct BltOp {
        OpType type = OpFill;
        int srcFd = -1;
        int srcStride = 0;
        unsigned int srcPhy = 0;   // dma-buf physical addr, MPP_PHY_ADDR mode
        QRect srcRect;
        QSize srcSize;
        QImage::Format srcFormat = QImage::Format_Invalid;
        QRectF dstRect;      // device-space dst (clip against systemClip)
        QRectF logicRect;    // logical-space dst passed by Qt (OpTransform)
        QColor fillColor;
        qreal opacity = 1.0;
        // CompositionMode_Source: the fill replaces the destination, alpha
        // included -- a plain register write with the blend stage off.
        bool srcCopy = false;   // OpFill / OpGradient
        QImage fallbackImg;  // shallow copy, for CPU fallback in flushToDst
        QRegion devClip;     // device-space clip snapshot taken when the op
                             // was recorded (state transform is correct at
                             // that point; at flush time it is not)
        QTransform transform;                 // OpTransform / OpPath
        bool projective = false;              // OpTransform: perspective row
        QPainterPath path;                    // OpPath
        Qt::FillRule fillRule = Qt::OddEvenFill;  // OpPath
        QBrush brush;                         // OpPath CPU fallback
        QPointF gradStart;                    // OpGradient, device-space
        QPointF gradEnd;
        QGradientStops gradStops;
        QGradient::Spread gradSpread = QGradient::PadSpread;
    };

    void drawImageCommon(const QRectF &r, const QRectF &sr,
                         int srcFd, int srcStride, const QSize &srcSize,
                         QImage::Format srcFormat, const QImage &fallbackImg);

    void flushPending();
    void flushToDst(const QVector<BltOp> &ops);
    void logFlushOp(const BltOp &op, bool cpuMode) const;
    void flushCpuWrites(const QRect &rect);
    // flushCpuWrites() with its time accumulated into *ns.
    void flushCpuWritesTimed(const QRect &rect, int64_t *ns);
    // The areas the CPU painted that no per-paint sync has covered. Runs
    // where a batch starts, before it emits any hardware command -- empty
    // in the steady state, since a paint syncs its own rect.
    void flushCpuWritesPending();
    // Submits what is queued and waits for it to complete, returning the
    // submission's error. The wait is counted as a CPU fallback's cost,
    // unless `hwNs` is given: the per-task trace drains after every
    // command, and there the wait is that command's own execution time
    // rather than a fallback's.
    artvg_error_t syncSubmittedHw(int64_t *hwNs = nullptr);
    QRegion effectiveClip() const;
    void updatePainterClip(const QPaintEngineState &st);
    void flushFill(const BltOp &op, const QRect &bufRect);
    void flushGradient(const BltOp &op, const QRect &bufRect);
    void flushBlit(const BltOp &op, const QRect &bufRect);
    void flushTransform(const BltOp &op, const QRect &bufRect);
    void flushProjective(const BltOp &op, const QRect &dr,
                         const QTransform &m);
    void flushPath(const BltOp &op, const QRect &bufRect);

    QImage *fallbackImage();
    // `what` names the draw entry point, for the fallback line in the
    // per-op trace.
    void paintFallback(const char *what,
                       const std::function<void(QPainter &)> &fn,
                       bool deviceCoords = false);
    // Every flush-time CPU fallback funnels through here, which is where
    // the diagnostics count it and classify it by why. Ops that reach the
    // hardware do not: they call the flush* methods directly.
    void fallbackPaintOp(const BltOp &op, CpuPath why);
#ifdef QDISP_PERF_ENABLE
    // hwNs is the measured hardware execution time, or -1 for a CPU-side
    // task, which the line charges for its whole cost instead. The line
    // goes into the current frame's buffer; see takeFrameTrace().
    void recordOp(const BltOp &op, int64_t buildNs, int64_t hwNs);
    // One line for a draw-time CPU fallback, which never enters the op
    // queue and so is invisible to recordOp(). clip is the extent it
    // flushes.
    void traceFallback(const char *what, const QRect &clip, int64_t rasterNs,
                       int64_t flushNs);
#endif
    void appendClipped(const BltOp &op);
    bool appendClippedSingle(const BltOp &op);  // OpTransform/OpPath
    void releaseLuts();

    bool getDmaPhy(int fd, unsigned int *phy);
    bool buildArtvgPath(const QPainterPath &p, artvg_path_t *apath);
    void makeGradient(const BltOp &op, artvg_gradient_t *g);
    // Shared by the affine and projective transform paths.
    QTransform transformMatrix(const BltOp &op, const QRect &dr) const;
    void makeBlendCtrl(const BltOp &op, artvg_ctrl_t *ctrl) const;
    void makeTransformBufs(const BltOp &op, const QRect &dr,
                           struct mpp_buf *src, struct mpp_buf *dst) const;
    static void makeMatrix(const QTransform &t, artvg_matrix_t *m,
                           bool projective = false);

    struct artvg *m_vg;

    uchar *m_dstBuf;
    int m_dstStride;
    QSize m_dstSize;
    QImage::Format m_dstFormat;
    int m_dstImageFd;
    unsigned int m_dstPhyAddr = 0;  // resolved in init(), MPP_PHY_ADDR mode
    bool m_dstPhyOk = false;

    QVector<BltOp> m_pending;
    QImage *m_fallbackImg;
    QRegion m_dirtyRegion;  // from QDisplayBackingStore::beginPaint()
    // CPU-painted areas not yet synced to memory: added where a fallback
    // paints, taken off again by flushCpuWrites().
    QRegion m_cpuWrote;
    QRegion m_painterClip; // QPainter clip (widget-local logical coords)
    int m_cycleId = 0;

    // LUTs of the batch just recorded, freed at the start of the next one:
    // by then that batch has run to completion and is done sampling them.
    QVector<artvg_projective_t *> m_lutsPending;

#ifdef QDISP_PERF_ENABLE
    PerfCounters m_perf;
    FrameTrace m_frameTrace;
    // Numbers the tasks of a paint session in the order the trace reports
    // them: one session can leave as several batches, and numbering each
    // batch from zero would repeat a number within the session.
    int m_opSeq = 0;
    // For the per-op trace; read right after the call that set them.
    int64_t m_lastSyncNs = 0;
    int64_t m_lastCpuSyncNs = 0;
    int64_t m_lastCpuRasterNs = 0;
    int64_t m_lastCpuFlushNs = 0;
#endif
};

#endif // ARTVGPAINTENGINE_H
