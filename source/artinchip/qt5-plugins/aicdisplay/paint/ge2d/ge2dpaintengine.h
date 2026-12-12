/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef GE2DPAINTENGINE_H
#define GE2DPAINTENGINE_H

#include <QPaintEngine>
#include <QImage>
#include <QVector>
#include <functional>

struct mpp_ge;

class Ge2dPaintEngine : public QPaintEngine
{
public:
    Ge2dPaintEngine();
    ~Ge2dPaintEngine() override;

    void init(struct mpp_ge *ge, int dmaHeapFd,
              void *dstBuf, int dstStride, QSize dstSize,
              QImage::Format dstFormat, int dstImageFd);

    void setDirtyRegion(const QRegion &r) { m_dirtyRegion = r; }

    bool begin(QPaintDevice *device) override;
    bool end() override;

    void updateState(const QPaintEngineState &state) override;

    void drawPixmap(const QRectF &r, const QPixmap &pm, const QRectF &sr) override;
    void drawImage(const QRectF &r, const QImage &img, const QRectF &sr,
                   Qt::ImageConversionFlags flags = Qt::AutoColor) override;
    void drawRects(const QRectF *rects, int rectCount) override;
    void drawRects(const QRect *rects, int rectCount) override;

    void drawLines(const QLineF *lines, int lineCount) override;
    void drawLines(const QLine *lines, int lineCount) override;
    void drawPath(const QPainterPath &path) override;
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
    struct BltOp {
        enum Type { BltImage, BltFill, BltRotate };
        Type type;
        int srcFd = -1;
        int srcStride = 0;
        QRect srcRect;
        QSize srcSize;
        QImage::Format srcFormat = QImage::Format_Invalid;
        QRectF dstRect;
        QColor fillColor;
        qreal opacity = 1.0;
        // CompositionMode_Source: the fill replaces the destination, alpha
        // included -- a plain register write with the blend stage off.
        bool srcCopy = false;   // BltFill
        QImage fallbackImg;  // shallow copy, for CPU fallback in flushToDst
        qreal rotM21 = 0.0;  // transform matrix m21 = -sin(angle) (BltRotate)
        qreal rotM11 = 1.0;  // transform matrix m11 = cos(angle) (BltRotate)
        QPointF rotCenter;   // original dst center before clip (BltRotate)
    };

    void flushPending();
    void flushToDst(const QVector<BltOp> &ops);
    void flushFillRect(const BltOp &op, const QRect &bufRect);
    void flushBlitImage(const BltOp &op, const QRect &bufRect);
    void flushRotate(const BltOp &op, const QRect &bufRect);

    QImage *fallbackImage();
    void paintFallback(const std::function<void(QPainter &)> &fn,
                       bool deviceCoords = false);
    QRegion effectiveClip() const;
    void appendClipped(const BltOp &op);

    struct mpp_ge *m_ge;

    uchar *m_dstBuf;
    int m_dstStride;
    QSize m_dstSize;
    QImage::Format m_dstFormat;
    int m_dstImageFd;

    QVector<BltOp> m_pending;
    QImage *m_fallbackImg;
    QRegion m_dirtyRegion;  // from QDisplayBackingStore::beginPaint()
    int m_cycleId = 0;

#ifdef GE2D_PERF_STATS
    struct {
        int fillCount = 0;
        int blitCount = 0;
        int rotateCount = 0;
    } m_hwOps;
    int64_t m_hwTimeNs = 0;
    int64_t m_emitSyncTimeNs = 0;
    int m_statFrameCount = 0;

    void perfCountOp(int type)
    {
        if (type == BltOp::BltFill)  ++m_hwOps.fillCount;
        if (type == BltOp::BltImage) ++m_hwOps.blitCount;
        if (type == BltOp::BltRotate) ++m_hwOps.rotateCount;
    }
    void perfRecordHw(int64_t opNs, int64_t emitSyncNs)
        { m_hwTimeNs += opNs; m_emitSyncTimeNs += emitSyncNs; }
    void perfMaybePrint();
#else
    void perfCountOp(int) {}
    void perfRecordHw(int64_t, int64_t) {}
    void perfMaybePrint() {}
#endif
};

#endif // GE2DPAINTENGINE_H
