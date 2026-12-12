/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "ge2dpaintengine.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"
#include "qdisplayplatformpixmap.h"

#include <QPainter>
#include <QtGui/private/qpaintengine_p.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <mpp_ge.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>

// PixmapTransform tells Qt the engine can handle scaled drawImage/drawPixmap
// natively. With this feature, Qt skips the internal translate()+scale()+brush
// workaround and calls our drawImage directly. However, Qt also skips the
// widget-offset translation, so we must apply state->transform()'s dx/dy to
// convert widget-local coordinates back to window coordinates.
static QRectF toWindow(const QTransform &t, const QRectF &r)
{
    if (t.type() <= QTransform::TxTranslate)
        return r.translated(t.dx(), t.dy());
    return r;
}

// QTransform::type() returns TxRotate only when shear components (m12,m21)
// are non-zero. At exactly 180°, sin=0 so m12=m21=0, and the matrix is
// classified as TxScale (uniform scale by -1). Detect this as pure rotation.
static bool isPureRotate(const QTransform &t)
{
    if (t.type() & QTransform::TxRotate)
        return true;
    // 180° rotation: m11=m22=-1, m21=m12=0.
    // QTransform sees uniform scale by -1 (no shear) → TxScale, not TxRotate.
    return t.m11() < 0 && t.m22() < 0
           && qFuzzyCompare(t.m11(), t.m22())
           && qFuzzyCompare(qAbs(t.m11()), 1.0)
           && qFuzzyCompare(t.m21(), 0.0)
           && qFuzzyCompare(t.m12(), 0.0);
}

// Effective alpha for a solid fill: the brush color alpha combined with
// the painter opacity, as the hardware fills with a single global alpha.
static int fillEffectiveAlpha(const QColor &color, qreal opacity)
{
    int a = color.alpha();
    if (opacity < 1.0)
        a = qRound(a * opacity);
    return a;
}

// The bytes a CompositionMode_Source fill leaves in the destination: the
// color as it is, with the effective alpha in its top byte. Qt's
// non-premultiplied store path computes the same, and zeroes for alpha 0.
static uint32_t sourceFillColor(const QColor &color, int alpha)
{
    if (alpha <= 0)
        return 0;
    return (color.rgba() & 0x00ffffffu) | ((uint32_t)alpha << 24);
}

static int64_t nowNs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * INT64_C(1000000000) + ts.tv_nsec;
}

static Qt::FillRule toFillRule(QPaintEngine::PolygonDrawMode m)
{
    return m == QPaintEngine::WindingMode ? Qt::WindingFill : Qt::OddEvenFill;
}

Ge2dPaintEngine::Ge2dPaintEngine()
    : QPaintEngine(PaintEngineFeatures(ConstantOpacity | PixmapTransform))
    , m_ge(nullptr)
    , m_dstBuf(nullptr)
    , m_dstStride(0)
    , m_dstFormat(QImage::Format_RGB32)
    , m_dstImageFd(-1)
    , m_fallbackImg(nullptr)
{
}

Ge2dPaintEngine::~Ge2dPaintEngine()
{
    delete m_fallbackImg;
}

void Ge2dPaintEngine::init(struct mpp_ge *ge, int,
                             void *dstBuf, int dstStride, QSize dstSize,
                             QImage::Format dstFormat, int dstImageFd)
{
    m_ge = ge;
    m_dstBuf = static_cast<uchar *>(dstBuf);
    m_dstStride = dstStride;
    m_dstSize = dstSize;
    m_dstFormat = dstFormat;
    m_dstImageFd = dstImageFd;

    delete m_fallbackImg;
    m_fallbackImg = nullptr;
}

bool Ge2dPaintEngine::begin(QPaintDevice *)
{
    m_pending.clear();
    m_cycleId++;
    return true;
}

bool Ge2dPaintEngine::end()
{
    flushPending();
    return true;
}

void Ge2dPaintEngine::updateState(const QPaintEngineState &)
{
}

void Ge2dPaintEngine::drawPixmap(const QRectF &r, const QPixmap &pm,
                                  const QRectF &sr)
{
    int t = state->transform().type();
    bool isRotate = isPureRotate(state->transform());

    if (isRotate) {
        // Rotation + non-uniform scale not supported by GE2D.
        // At 180°, TxScale IS the rotation itself (m11=m22=-1), so
        // only fall back when additional scale is present (TxRotate set).
        if ((t & QTransform::TxRotate) && (t & QTransform::TxScale)) {
            qdisplay_debug("drawPixmap: rotate+scale fallback");
            QImage pmImg = pm.toImage();
            paintFallback([&](QPainter &p) { p.drawImage(r, pmImg, sr); }, false);
            return;
        }
    } else if (t > QTransform::TxScale) {
        // Shear / projective: not supported
        qdisplay_debug("drawPixmap: TxScale fallback");
        QImage pmImg = pm.toImage();
        paintFallback([&](QPainter &p) { p.drawImage(r, pmImg, sr); }, false);
        return;
    }

    // Check for DMA-BUF backed pixmap (QDisplayPlatformPixmap)
    QPlatformPixmap *platPm = pm.handle();
    if (platPm && platPm->classId() == QDisplayPlatformPixmap::QDisplayPixmapClass) {
        auto *aicPm = static_cast<QDisplayPlatformPixmap *>(platPm);
        qdisplay_debug("drawPixmap: QDisplayPixmapClass hasDmaBuf=%d dmaFormat=%d",
                     aicPm->hasDmaBuf(), (int)aicPm->dmaFormat());
        if (aicPm->hasDmaBuf() &&
            aicPm->dmaFormat() != QImage::Format_ARGB32_Premultiplied) {
            const QPainter::CompositionMode cm = state->compositionMode();
            if (cm != QPainter::CompositionMode_SourceOver
                && !qdisplay_source_is_opaque_copy(cm, aicPm->dmaFormat(),
                                                   state->opacity())) {
                qdisplay_debug("drawPixmap: composition mode fallback");
                QImage pmImg = pm.toImage();
                paintFallback([&](QPainter &p) { p.drawImage(r, pmImg, sr); }, false);
                return;
            }
            BltOp op;
            if (isRotate) {
                op.type = BltOp::BltRotate;
                op.rotM21 = state->transform().m21();
                op.rotM11 = state->transform().m11();
                op.dstRect = state->transform().mapRect(r);
                op.rotCenter = op.dstRect.center();
            } else {
                op.type = BltOp::BltImage;
                op.dstRect = toWindow(state->transform(), r);
            }
            op.srcFd = aicPm->dmaBufFd();
            op.srcStride = aicPm->dmaStride();
            op.srcRect = sr.toAlignedRect();
            op.srcSize = aicPm->dmaSize();
            op.srcFormat = aicPm->dmaFormat();
            op.opacity = state->opacity();
            op.fallbackImg = pm.toImage();

            appendClipped(op);
            return;
        }
    }

    // Fallback: raster painter
    QImage pmImg = pm.toImage();
    paintFallback([&](QPainter &p) { p.drawImage(r, pmImg, sr); }, false);
}

void Ge2dPaintEngine::drawImage(const QRectF &r, const QImage &img,
                                 const QRectF &sr,
                                 Qt::ImageConversionFlags flags)
{
    Q_UNUSED(flags)

    int t = state->transform().type();
    bool isRotate = isPureRotate(state->transform());

    if (isRotate) {
        if ((t & QTransform::TxRotate) && (t & QTransform::TxScale)) {
            qdisplay_debug("drawImage: rotate+scale fallback");
            paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
            return;
        }
    } else if (t > QTransform::TxScale) {
        qdisplay_debug("drawImage: TxScale fallback");
        paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    const QPainter::CompositionMode cm = state->compositionMode();
    if (cm != QPainter::CompositionMode_SourceOver
        && !qdisplay_source_is_opaque_copy(cm, img.format(),
                                           state->opacity())) {
        qdisplay_debug("drawImage: composition mode fallback");
        paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    if (img.format() == QImage::Format_ARGB32_Premultiplied) {
        qdisplay_debug("drawImage: Format_ARGB32_Premultiplied fallback");
        paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    // Check for DMA-BUF backed QImage from aicimage decode
    bool ok = false;
    quintptr origAddr = img.text(QStringLiteral("AicDmaBufAddr")).toULongLong(&ok);
    if (!ok || origAddr != reinterpret_cast<quintptr>(img.constBits())) {
        qdisplay_debug("drawImage: AicDmaBufAddr fallback");
        paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }
    int srcFd = img.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
    if (!ok || srcFd < 0) {
        qdisplay_debug("drawImage: AicDmaBuf fallback");
        paintFallback([&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    qdisplay_debug("drawImage: DMA-BUF fd=%d %dx%d fmt=%d dst=(%d,%d %dx%d)",
                 srcFd, img.width(), img.height(), (int)img.format(),
                 (int)r.x(), (int)r.y(), (int)r.width(), (int)r.height());

    BltOp op;
    if (isRotate) {
        op.type = BltOp::BltRotate;
        op.rotM21 = state->transform().m21();
        op.rotM11 = state->transform().m11();
        op.dstRect = state->transform().mapRect(r);
        op.rotCenter = op.dstRect.center();
    } else {
        op.type = BltOp::BltImage;
        op.dstRect = toWindow(state->transform(), r);
    }
    op.srcFd = srcFd;
    op.srcStride = img.bytesPerLine();
    op.srcRect = sr.toAlignedRect();
    op.srcSize = img.size();
    op.srcFormat = img.format();
    op.opacity = state->opacity();
    op.fallbackImg = img;  // shallow copy for potential CPU fallback

    appendClipped(op);
}

// Clips a BltOp's destination rect against the effective clip region,
// adjusting srcRect proportionally. Produces multiple BltOps if the
// destination falls across multiple clip rects.
void Ge2dPaintEngine::appendClipped(const BltOp &op)
{
    QRegion clip = effectiveClip();
    if (clip.isEmpty()) {
        m_pending.append(op);
        return;
    }

    if (op.type == BltOp::BltFill) {
        QRegion fill(QRegion(op.dstRect.toAlignedRect()) & clip);
        for (const QRect &cr : fill.rects()) {
            BltOp clipped = op;
            clipped.dstRect = QRectF(cr);
            m_pending.append(clipped);
        }
    } else if (op.type == BltOp::BltRotate) {
        // Rotation: clip destination only; source must stay full-size
        // because rotation maps pixels non-linearly. Proportional src
        // adjustment used for BltImage does not apply here.
        QRect dst = op.dstRect.toAlignedRect();
        QRegion visible(QRegion(dst) & clip);
        if (visible.isEmpty())
            qdisplay_debug("rotate clipped empty: dst=(%d,%d %dx%d)",
                         dst.x(), dst.y(), dst.width(), dst.height());
        for (const QRect &cr : visible.rects()) {
            BltOp clipped = op;
            clipped.dstRect = QRectF(cr);
            clipped.rotCenter = op.dstRect.center();
            m_pending.append(clipped);
        }
    } else {
        // BltImage: dstRect may need proportional srcRect adjustment
        QRect dst = op.dstRect.toAlignedRect();
        QRegion visible(QRegion(dst) & clip);
        QSizeF dstSize = op.dstRect.size();
        QSizeF srcSize = op.srcRect.size();
        for (const QRect &cr : visible.rects()) {
            BltOp clipped = op;
            clipped.dstRect = QRectF(cr);
            if (dstSize.width() > 0 && dstSize.height() > 0) {
                qreal sx = srcSize.width() / dstSize.width();
                qreal sy = srcSize.height() / dstSize.height();
                QRectF sr = op.srcRect;
                sr.setX(sr.x() + (cr.x() - dst.x()) * sx);
                sr.setY(sr.y() + (cr.y() - dst.y()) * sy);
                sr.setWidth(cr.width() * sx);
                sr.setHeight(cr.height() * sy);
                clipped.srcRect = sr.toAlignedRect();
            }
            m_pending.append(clipped);
        }
    }
}

// Returns the effective clip region for fill operations, combining the
// per-widget systemClip (set by drawWidget before paintEvent) with the
// QPainter's user clip as fallback.
QRegion Ge2dPaintEngine::effectiveClip() const
{
    QRegion sc = systemClip();
    if (!sc.isEmpty())
        return sc;
    if (!m_dirtyRegion.isEmpty())
        return m_dirtyRegion;
    return QRegion();
}

// Returns true if the hardware fillrect can safely handle this rect
static bool canFillHardware(const QPaintEngineState *s)
{
    if (s->brush().style() != Qt::SolidPattern)
        return false;
    const QPainter::CompositionMode cm = s->compositionMode();
    // CompositionMode_Source (the root widget's background) is a plain
    // write of the color register with the blend off; the painter opacity
    // only scales its alpha byte, so it costs no more than an opaque fill.
    if (cm == QPainter::CompositionMode_SourceOver)
        return true;
    return cm == QPainter::CompositionMode_Source;
}

void Ge2dPaintEngine::drawRects(const QRectF *rects, int rectCount)
{
    if (rectCount <= 0)
        return;

    if (!canFillHardware(state)) {
        qdisplay_debug("drawRects #%d: fallback compos=%d brushStyle=%d alpha=%d",
                     m_cycleId, (int)state->compositionMode(),
                     (int)state->brush().style(), state->brush().color().alpha());
        paintFallback([&](QPainter &p) {
            p.setPen(Qt::NoPen);
            p.setBrush(state->brush());
            p.drawRects(rects, rectCount);
        }, true);
        return;
    }

    QColor color = state->brush().color();
    for (int i = 0; i < rectCount; i++) {
        BltOp op;
        op.type = BltOp::BltFill;
        op.dstRect = rects[i];
        op.fillColor = color;
        op.opacity = state->opacity();
        op.srcCopy = (state->compositionMode()
                      == QPainter::CompositionMode_Source);
        appendClipped(op);
    }
}

void Ge2dPaintEngine::drawRects(const QRect *rects, int rectCount)
{
    if (rectCount <= 0)
        return;

    if (!canFillHardware(state)) {
        paintFallback([&](QPainter &p) {
            p.setPen(Qt::NoPen);
            p.setBrush(state->brush());
            p.drawRects(rects, rectCount);
        }, true);
        return;
    }

    QColor color = state->brush().color();
    for (int i = 0; i < rectCount; i++) {
        BltOp op;
        op.type = BltOp::BltFill;
        op.dstRect = QRectF(rects[i]);
        op.fillColor = color;
        op.opacity = state->opacity();
        op.srcCopy = (state->compositionMode()
                      == QPainter::CompositionMode_Source);
        appendClipped(op);
    }
}

// QPainter applies PrimitiveTransform emulation for TxTranslate matrices
// on drawRects/drawLines/drawPoints/drawEllipse — coordinates already
// in device space when the engine sees them.  Must use deviceCoords=true.
void Ge2dPaintEngine::drawLines(const QLineF *lines, int count)
{
    paintFallback([&](QPainter &p) { p.drawLines(lines, count); }, true);
}

void Ge2dPaintEngine::drawLines(const QLine *lines, int count)
{
    paintFallback([&](QPainter &p) { p.drawLines(lines, count); }, true);
}

// drawPath/drawPolygon: for non-identity matrices QPainter routes through
// draw_helper, engine is only called when matrix is identity → false is fine.
// If PainterPaths is added later, coordinates would still be in logical
// space when the engine is called → deviceCoords=false remains correct.
void Ge2dPaintEngine::drawPath(const QPainterPath &path)
{
    paintFallback([&](QPainter &p) { p.drawPath(path); });
}

void Ge2dPaintEngine::drawPoints(const QPointF *points, int count)
{
    paintFallback([&](QPainter &p) { p.drawPoints(points, count); }, true);
}

void Ge2dPaintEngine::drawPoints(const QPoint *points, int count)
{
    paintFallback([&](QPainter &p) { p.drawPoints(points, count); }, true);
}

void Ge2dPaintEngine::drawPolygon(const QPointF *points, int count,
                                   PolygonDrawMode mode)
{
    paintFallback([&](QPainter &p) {
        p.drawPolygon(points, count, toFillRule(mode));
    });
}

void Ge2dPaintEngine::drawPolygon(const QPoint *points, int count,
                                   PolygonDrawMode mode)
{
    paintFallback([&](QPainter &p) {
        p.drawPolygon(points, count, toFillRule(mode));
    });
}

// drawTextItem: QPainter does not apply PrimitiveTransform emulation
// (qpainter.cpp:6575), position is in logical coordinates.
// drawImage/drawPixmap: PixmapTransform declared, QPainter does not
// add dx/dy (qpainter.cpp:5286), coordinates are in logical space.
void Ge2dPaintEngine::drawTextItem(const QPointF &pos, const QTextItem &ti)
{
    paintFallback([&](QPainter &p) { p.drawTextItem(pos, ti); });
}

void Ge2dPaintEngine::drawEllipse(const QRectF &r)
{
    paintFallback([&](QPainter &p) { p.drawEllipse(r); }, true);
}

void Ge2dPaintEngine::drawEllipse(const QRect &r)
{
    paintFallback([&](QPainter &p) { p.drawEllipse(r); }, true);
}

// --- Private helpers ---

void Ge2dPaintEngine::flushPending()
{
    if (m_pending.isEmpty())
        return;
    if (!m_ge || m_dstImageFd < 0)
        return;

    flushToDst(m_pending);
    m_pending.clear();
}

void Ge2dPaintEngine::flushToDst(const QVector<BltOp> &ops)
{
    int64_t t0;
    int64_t t1;
    int64_t opTime;
    QRect bufRect(0, 0, m_dstSize.width(), m_dstSize.height());

    t0 = nowNs();
    for (const BltOp &op : ops) {
        perfCountOp(op.type);
        switch (op.type) {
        case BltOp::BltFill:
            flushFillRect(op, bufRect);
            break;
        case BltOp::BltImage:
            flushBlitImage(op, bufRect);
            break;
        case BltOp::BltRotate:
            flushRotate(op, bufRect);
            break;
        }
    }

    t1 = nowNs();
    opTime = t1 - t0;

    mpp_ge_emit(m_ge);
    mpp_ge_sync(m_ge);
    int64_t t2 = nowNs();
    perfRecordHw(opTime, t2 - t1);

    perfMaybePrint();
}

#ifdef GE2D_PERF_STATS
void Ge2dPaintEngine::perfMaybePrint()
{
    if (++m_statFrameCount < 60)
        return;
    m_statFrameCount = 0;
    qDebug("GE2D stats:");
    qDebug("  hardware: fill=%d blit=%d rotate=%d  time=%.2f ms",
           m_hwOps.fillCount, m_hwOps.blitCount,
           m_hwOps.rotateCount, m_hwTimeNs / 1000000.0);
    qDebug("  emit+sync time=%.2f ms",
           m_emitSyncTimeNs / 1000000.0);
    m_hwOps = {};
    m_hwTimeNs = 0;
    m_emitSyncTimeNs = 0;
}
#endif

void Ge2dPaintEngine::flushFillRect(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    if (dr.isEmpty())
        return;
    if (dr.width() < 4 || dr.height() < 4) {
        QImage *fb = fallbackImage();
        if (fb) {
            QPainter p(fb);
            // The op's own mode: a small rect must not turn a Source fill
            // into a blend.
            const QPainter::CompositionMode cm =
                op.srcCopy ? QPainter::CompositionMode_Source
                           : QPainter::CompositionMode_SourceOver;
            p.setCompositionMode(cm);
            p.setOpacity(op.opacity);
            p.fillRect(dr, op.fillColor);
            p.end();
        }
        return;
    }

    const int a = fillEffectiveAlpha(op.fillColor, op.opacity);
    // A Source fill writes the color with the effective alpha on top; the
    // rest write the color's own alpha and let the blend apply the opacity.
    const uint32_t fillColor = op.srcCopy ? sourceFillColor(op.fillColor, a)
                                          : op.fillColor.rgba();

    qdisplay_debug("GE2D fillrect #%d dst=(%d,%d %dx%d) color=0x%08x alpha=%d",
                 m_cycleId,
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 fillColor, a);
    struct ge_fillrect fill = {};
    fill.type = GE_NO_GRADIENT;
    fill.start_color = fillColor;
    fill.dst_buf.buf_type = MPP_DMA_BUF_FD;
    fill.dst_buf.fd[0] = m_dstImageFd;
    fill.dst_buf.stride[0] = m_dstStride;
    fill.dst_buf.size = {m_dstSize.width(), m_dstSize.height()};
    fill.dst_buf.format = mpp_format_from_qimage(m_dstFormat);
    fill.dst_buf.crop_en = 1;
    fill.dst_buf.crop = {dr.x(), dr.y(), dr.width(), dr.height()};
    // A Source fill keeps the blend off: the register carries all four
    // bytes, alpha included. SourceOver folds the painter opacity into the
    // global alpha instead; GE_PD_NONE is fs: sa, fd: 1.0-sa.
    if (!op.srcCopy && a < 255) {
        fill.ctrl.alpha_en = 1;
        fill.ctrl.alpha_rules = GE_PD_NONE;
        fill.ctrl.src_alpha_mode = 1;
        fill.ctrl.src_global_alpha = a;
    }

    mpp_ge_fillrect(m_ge, &fill);
}

void Ge2dPaintEngine::flushBlitImage(const BltOp &op, const QRect &bufRect)
{
    struct ge_bitblt blt = {};
    blt.src_buf.buf_type = MPP_DMA_BUF_FD;
    blt.src_buf.fd[0] = op.srcFd;
    blt.src_buf.stride[0] = op.srcStride;
    blt.src_buf.size = {op.srcSize.width(), op.srcSize.height()};
    blt.src_buf.format = mpp_format_from_qimage(op.srcFormat);
    blt.src_buf.crop_en = 1;
    blt.src_buf.crop = {op.srcRect.x(), op.srcRect.y(),
                        op.srcRect.width(), op.srcRect.height()};

    if (blt.src_buf.crop.x + blt.src_buf.crop.width > op.srcSize.width())
        blt.src_buf.crop.width = op.srcSize.width() - blt.src_buf.crop.x;
    if (blt.src_buf.crop.y + blt.src_buf.crop.height > op.srcSize.height())
        blt.src_buf.crop.height = op.srcSize.height() - blt.src_buf.crop.y;

    QRect dr = op.dstRect.toAlignedRect();
    QRect clippedDr = dr & bufRect;
    if (clippedDr.isEmpty())
        return;
    if (clippedDr != dr) {
        QSizeF dstSz = op.dstRect.size();
        QSizeF srcSz = op.srcRect.size();
        if (dstSz.width() > 0 && dstSz.height() > 0) {
            qreal sx = srcSz.width() / dstSz.width();
            qreal sy = srcSz.height() / dstSz.height();
            QRectF sr = op.srcRect;
            sr.setX(sr.x() + (clippedDr.x() - dr.x()) * sx);
            sr.setY(sr.y() + (clippedDr.y() - dr.y()) * sy);
            sr.setWidth(clippedDr.width() * sx);
            sr.setHeight(clippedDr.height() * sy);
            blt.src_buf.crop = {qRound(sr.x()), qRound(sr.y()),
                                qRound(sr.width()), qRound(sr.height())};
            if (blt.src_buf.crop.x + blt.src_buf.crop.width > op.srcSize.width())
                blt.src_buf.crop.width = op.srcSize.width() - blt.src_buf.crop.x;
            if (blt.src_buf.crop.y + blt.src_buf.crop.height > op.srcSize.height())
                blt.src_buf.crop.height = op.srcSize.height() - blt.src_buf.crop.y;
        }
        dr = clippedDr;
    }
    blt.dst_buf.buf_type = MPP_DMA_BUF_FD;
    blt.dst_buf.fd[0] = m_dstImageFd;
    blt.dst_buf.stride[0] = m_dstStride;
    blt.dst_buf.size = {m_dstSize.width(), m_dstSize.height()};
    blt.dst_buf.format = mpp_format_from_qimage(m_dstFormat);
    blt.dst_buf.crop_en = 1;
    blt.dst_buf.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    if (op.srcFormat == QImage::Format_ARGB32 || op.opacity != 1.0) {
        blt.ctrl.alpha_en = 1;
        blt.ctrl.alpha_rules = GE_PD_NONE;
        if (op.srcFormat == QImage::Format_ARGB32) {
            if (op.opacity != 1.0) {
                blt.ctrl.src_alpha_mode = 2;
                blt.ctrl.src_global_alpha = qRound(op.opacity * 255);
            } else {
                blt.ctrl.src_alpha_mode = 0;
            }
        } else {
            blt.ctrl.src_alpha_mode = 1;
            blt.ctrl.src_global_alpha = qRound(op.opacity * 255);
        }
    }

    if (blt.src_buf.crop.width < 4 || blt.src_buf.crop.height < 4
        || dr.width() < 4 || dr.height() < 4) {
        QImage *fb = fallbackImage();
        if (fb) {
            QPainter p(fb);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.setOpacity(op.opacity);
            p.drawImage(QRectF(dr), op.fallbackImg,
                        QRectF(blt.src_buf.crop.x, blt.src_buf.crop.y,
                               blt.src_buf.crop.width, blt.src_buf.crop.height));
            p.end();
        }
        return;
    }

    qdisplay_debug("GE2D bitblt src=(%d,%d %dx%d) dst=(%d,%d %dx%d) fmt=%d alpha=%d",
                 blt.src_buf.crop.x, blt.src_buf.crop.y,
                 blt.src_buf.crop.width, blt.src_buf.crop.height,
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 (int)op.srcFormat, blt.ctrl.alpha_en);

    mpp_ge_bitblt(m_ge, &blt);
}

void Ge2dPaintEngine::flushRotate(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    if (dr.isEmpty())
        return;

    struct ge_rotation rot;
    memset(&rot, 0, sizeof(rot));

    rot.src_buf.buf_type = MPP_DMA_BUF_FD;
    rot.src_buf.fd[0] = op.srcFd;
    rot.src_buf.stride[0] = op.srcStride;
    rot.src_buf.size = {op.srcSize.width(), op.srcSize.height()};
    rot.src_buf.format = mpp_format_from_qimage(op.srcFormat);
    rot.src_buf.crop_en = 1;
    rot.src_buf.crop = {op.srcRect.x(), op.srcRect.y(),
                        op.srcRect.width(), op.srcRect.height()};
    if (rot.src_buf.crop.x + rot.src_buf.crop.width > op.srcSize.width())
        rot.src_buf.crop.width = op.srcSize.width() - rot.src_buf.crop.x;
    if (rot.src_buf.crop.y + rot.src_buf.crop.height > op.srcSize.height())
        rot.src_buf.crop.height = op.srcSize.height() - rot.src_buf.crop.y;
    rot.src_rot_center.x = rot.src_buf.crop.x + rot.src_buf.crop.width / 2;
    rot.src_rot_center.y = rot.src_buf.crop.y + rot.src_buf.crop.height / 2;

    rot.dst_buf.buf_type = MPP_DMA_BUF_FD;
    rot.dst_buf.fd[0] = m_dstImageFd;
    rot.dst_buf.stride[0] = m_dstStride;
    rot.dst_buf.size = {m_dstSize.width(), m_dstSize.height()};
    rot.dst_buf.format = mpp_format_from_qimage(m_dstFormat);
    rot.dst_buf.crop_en = 1;
    rot.dst_buf.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    rot.dst_rot_center.x = qRound(op.rotCenter.x()) - dr.x();
    rot.dst_rot_center.y = qRound(op.rotCenter.y()) - dr.y();

    rot.angle_sin = (int)(op.rotM21 * 4096);
    rot.angle_cos = (int)(op.rotM11 * 4096);

    if (op.srcFormat == QImage::Format_ARGB32 || op.opacity != 1.0) {
        rot.ctrl.alpha_en = 1;
        rot.ctrl.alpha_rules = GE_PD_NONE;
        if (op.srcFormat == QImage::Format_ARGB32) {
            if (op.opacity != 1.0) {
                rot.ctrl.src_alpha_mode = 2;
                rot.ctrl.src_global_alpha = qRound(op.opacity * 255);
            } else {
                rot.ctrl.src_alpha_mode = 0;
            }
        } else {
            rot.ctrl.src_alpha_mode = 1;
            rot.ctrl.src_global_alpha = qRound(op.opacity * 255);
        }
    }

    if (rot.src_buf.crop.width < 4 || rot.src_buf.crop.height < 4
        || dr.width() < 4 || dr.height() < 4) {
        QImage *fb = fallbackImage();
        if (fb) {
            QPainter p(fb);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.setOpacity(op.opacity);
            p.setClipRect(dr);
            p.translate(op.rotCenter);
            qreal deg = atan2(-op.rotM21, op.rotM11) * 180.0 / M_PI;
            p.rotate(deg);
            p.drawImage(QPointF(-op.srcRect.width() / 2.0,
                                -op.srcRect.height() / 2.0),
                        op.fallbackImg, QRectF(op.srcRect));
            p.end();
        }
        return;
    }

    qdisplay_debug("GE2D rotate: m21=%.4f m11=%.4f sin=%d cos=%d",
                 op.rotM21, op.rotM11,
                 rot.angle_sin, rot.angle_cos);
    qdisplay_debug("  src_buf: fd=%d stride=%d size=%dx%d fmt=%d"
                 " crop_en=%d crop=(%d,%d %dx%d)"
                 " rot_center=(%d,%d)",
                 rot.src_buf.fd[0], rot.src_buf.stride[0],
                 rot.src_buf.size.width, rot.src_buf.size.height,
                 rot.src_buf.format,
                 rot.src_buf.crop_en,
                 rot.src_buf.crop.x, rot.src_buf.crop.y,
                 rot.src_buf.crop.width, rot.src_buf.crop.height,
                 rot.src_rot_center.x, rot.src_rot_center.y);
    qdisplay_debug("  dst_buf: fd=%d stride=%d size=%dx%d fmt=%d"
                 " crop_en=%d crop=(%d,%d %dx%d)"
                 " rot_center=(%d,%d)",
                 rot.dst_buf.fd[0], rot.dst_buf.stride[0],
                 rot.dst_buf.size.width, rot.dst_buf.size.height,
                 rot.dst_buf.format,
                 rot.dst_buf.crop_en,
                 rot.dst_buf.crop.x, rot.dst_buf.crop.y,
                 rot.dst_buf.crop.width, rot.dst_buf.crop.height,
                 rot.dst_rot_center.x, rot.dst_rot_center.y);

    mpp_ge_rotate(m_ge, &rot);
}

QImage *Ge2dPaintEngine::fallbackImage()
{
    if (!m_dstBuf)
        return nullptr;
    if (!m_fallbackImg)
        m_fallbackImg = new QImage(m_dstBuf, m_dstSize.width(),
                                    m_dstSize.height(), m_dstStride,
                                    m_dstFormat);
    return m_fallbackImg;
}

void Ge2dPaintEngine::paintFallback(const std::function<void(QPainter &)> &fn,
                                     bool deviceCoords)
{
    flushPending();

    QImage *fb = fallbackImage();
    if (!fb)
        return;
    QPainter fbPainter(fb);
    fbPainter.setCompositionMode(state->compositionMode());
    fbPainter.setOpacity(state->opacity());
    fbPainter.setPen(state->pen());
    fbPainter.setBrush(state->brush());
    fbPainter.setFont(state->font());
    fbPainter.setRenderHints(state->renderHints());

    // Set clip BEFORE transform: effectiveClip() returns either systemClip
    // (set by drawWidget) or dirtyRegion (full window fallback). It must be
    // set before transform to avoid coordinate doubling (device vs logical).
    // An empty result means none of this draw is inside the region being
    // repainted, and Qt hands the widget's draws over regardless: painting
    // it anyway would composite it again over pixels that are not being
    // repainted (a semi-transparent glyph edge grows bolder every time).
    QRegion clip = effectiveClip();
    if (clip.isEmpty())
        return;
    fbPainter.setClipRegion(clip);

    // drawImage/drawPixmap/drawRects already receive paint-device
    // coordinates; text/path/line/ellipse receive logical coordinates
    // that need the widget-to-device transform.
    if (!deviceCoords)
        fbPainter.setTransform(state->transform());

    fn(fbPainter);
    fbPainter.end();
}
