/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "artvgpaintengine.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"
#include "qdisplayplatformpixmap.h"

#include <QPainter>
#include <QDebug>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include <dma_allocator.h>

// Block size of the projective LUT, and therefore the alignment of its
// grid. It must match ARTVG_PROJECTIVE_LUT_BLOCK_* passed to
// artvg_projective_allocate() in flushProjective.
static const int kProjectiveLutAlign = 16;

// PixmapTransform tells Qt the engine can handle scaled drawImage/drawPixmap
// natively. With this feature, Qt skips the internal translate()+scale()+brush
// workaround and calls our drawImage directly. However, Qt also skips the
// widget-offset translation, so the engine maps the logical rect through
// state->transform() itself (see drawImageCommon).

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

// Same criterion as Qt's raster engine (qtransform.cpp,
// needsPerspectiveClipping): the smallest w over the given rect. A quad
// with w <= 0 somewhere has no finite mapping and must be rasterized.
static bool needsPerspectiveClipping(const QRectF &rect, const QTransform &t)
{
    const qreal wx = qMin(t.m13() * rect.left(), t.m13() * rect.right());
    const qreal wy = qMin(t.m23() * rect.top(), t.m23() * rect.bottom());
    return wx + wy + t.m33() < 1e-6;
}

// Relative change of w across the source image: below ~0.1% the mapping
// is affine for all practical purposes -- about a pixel of shift at the
// far corner of a screen-sized quad -- so the cheaper artvg_affine path
// gives the same picture.
static bool perspectiveIsVisible(const QTransform &t, const QSizeF &srcSize)
{
    const qreal w0 = qMax(qAbs(t.m33()), 1e-9);
    const qreal dw = qAbs(t.m13()) * srcSize.width()
                   + qAbs(t.m23()) * srcSize.height();
    return dw > 1e-3 * w0;
}

// A LUT block straddling the vanishing line interpolates straight through
// infinity, which the hardware paints as a mis-mapped band along the quad
// edge. That line is where the third column of the inverse matrix changes
// sign; the column is linear in the dst coordinates, so its sign at the
// four grid corners settles the whole grid.
//
// The inverse's column, not the forward matrix's: the forward one
// describes the source-side plane, a different line in a different plane,
// and evaluating it on dst coordinates never fires.
static bool perspectiveIsMonotone(const QTransform &t, const QSize &dstSize)
{
    bool invertible = false;
    const QTransform inv = t.inverted(&invertible);
    if (!invertible)
        return false;

    const qreal x = ((dstSize.width() + kProjectiveLutAlign - 1)
                     / kProjectiveLutAlign) * kProjectiveLutAlign;
    const qreal y = ((dstSize.height() + kProjectiveLutAlign - 1)
                     / kProjectiveLutAlign) * kProjectiveLutAlign;
    const qreal w00 = inv.m33();
    const qreal w10 = x * inv.m13() + inv.m33();
    const qreal w01 = y * inv.m23() + inv.m33();
    const qreal w11 = x * inv.m13() + y * inv.m23() + inv.m33();
    return (w00 > 0 && w10 > 0 && w01 > 0 && w11 > 0)
        || (w00 < 0 && w10 < 0 && w01 < 0 && w11 < 0);
}

static Qt::FillRule toFillRule(QPaintEngine::PolygonDrawMode m)
{
    return m == QPaintEngine::WindingMode ? Qt::WindingFill : Qt::OddEvenFill;
}

#ifdef QDISP_PERF_ENABLE
using CpuPath = ArtVGPaintEngine::CpuPath;

static const char *cpuPathName(CpuPath why)
{
    switch (why) {
    case CpuPath::None:           return "hw";
    case CpuPath::Tiny:           return "tiny";
    case CpuPath::Crossing:       return "crossing";
    case CpuPath::VanishingLine:  return "vanishing-line";
    case CpuPath::LutAlloc:       return "lut-alloc";
    case CpuPath::ProjCall:       return "projective-call";
    case CpuPath::GradientFail:   return "gradient-fail";
    case CpuPath::BlitFail:       return "blit-fail";
    case CpuPath::AffineFail:     return "affine-fail";
    case CpuPath::PathFail:       return "path-fail";
    case CpuPath::FragmentedClip: return "fragmented-clip";
    case CpuPath::PathStopAlpha:  return "path-stop-alpha";
    }
    return "unknown";
}
#endif // QDISP_PERF_ENABLE

// PerspectiveTransform is not just a claim: the engine maps projective
// images itself (flushProjective). Without the bit Qt diverts every
// non-affine drawImage/drawPixmap into a QBrush + drawRect emulation,
// which reaches drawRects() and stops there, so the projective path
// would never run.
ArtVGPaintEngine::ArtVGPaintEngine()
    : QPaintEngine(PaintEngineFeatures(ConstantOpacity | PixmapTransform
                                       | PrimitiveTransform
                                       | PerspectiveTransform
                                       | PainterPaths | BrushStroke
                                       | LinearGradientFill | AlphaBlend))
    , m_vg(nullptr)
    , m_dstBuf(nullptr)
    , m_dstStride(0)
    , m_dstFormat(QImage::Format_RGB32)
    , m_dstImageFd(-1)
    , m_fallbackImg(nullptr)
{
}

ArtVGPaintEngine::~ArtVGPaintEngine()
{
    // Reached through ArtvgEngine::shutdown(), which destroys this
    // engine while the vg context is still alive.
    releaseLuts();
    delete m_fallbackImg;
}

void ArtVGPaintEngine::releaseLuts()
{
    if (m_lutsPending.isEmpty())
        return;
    if (m_vg) {
        for (artvg_projective_t *lut : m_lutsPending)
            artvg_projective_free(m_vg, lut);
    }
    m_lutsPending.clear();
}

void ArtVGPaintEngine::init(struct artvg *vg, void *dstBuf, int dstStride,
                            QSize dstSize, QImage::Format dstFormat,
                            int dstImageFd)
{
    m_vg = vg;
    m_dstBuf = static_cast<uchar *>(dstBuf);
    m_dstStride = dstStride;
    m_dstSize = dstSize;
    m_dstFormat = dstFormat;
    m_dstImageFd = dstImageFd;
    // Resolve the backing store physical address once: it is the engine's
    // own dma-buf, stable for the whole session (unlike the lib's FD mode,
    // no fd->phy table entry has to be registered and kept fresh).
    m_dstPhyOk = dstImageFd >= 0 && getDmaPhy(dstImageFd, &m_dstPhyAddr);

    delete m_fallbackImg;
    m_fallbackImg = nullptr;
    // The store fills the new image with the CPU right after this (see
    // QDisplayBackingStore::resize()), and that fill does not come through
    // flushCpuWrites(). Note the whole buffer, so the next batch writes it
    // back before any hardware command touches the same lines -- otherwise
    // a later writeback of those stale lines would undo its output.
    m_cpuWrote = QRect(0, 0, m_dstSize.width(), m_dstSize.height());
}

bool ArtVGPaintEngine::begin(QPaintDevice *)
{
    const QRegion sysClip = systemClip();

    m_pending.clear();
    m_cycleId++;
    QDISP_PERF(m_opSeq = 0);
    // QPainter clips do not survive a begin()/end() session: Qt restores
    // the painter state between widgets, and a session that never sets a
    // clip must not inherit the previous session's region. If this
    // session does have a clip, Qt re-sends it via updateState before
    // the first draw command.
    m_painterClip = QRegion();
    // Probe: what exactly does Qt give us as the system clip, and in
    // which coordinate system? Partial repaints must not paint outside
    // the dirty region or overlapped sibling widgets get covered.
    if (!sysClip.isEmpty()) {
        const QRect r = sysClip.boundingRect();
        qdisplay_debug("ArtVG begin #%d systemClip=(%d,%d %dx%d)",
                     m_cycleId, r.x(), r.y(), r.width(), r.height());
    }
    return true;
}

bool ArtVGPaintEngine::end()
{
    flushPending();
    return true;
}

void ArtVGPaintEngine::updateState(const QPaintEngineState &st)
{
    // Track QPainter clips (setClipRect/setClipRegion/setClipPath).
    // Widget paint systems deliver partial repaint regions through the
    // painter clip in widget-local logical coordinates; without them we
    // would paint outside the region Qt asked for and cover overlapped
    // sibling widgets (the raster engine applies these clips).
    if (st.state() & (QPaintEngine::DirtyClipRegion
                      | QPaintEngine::DirtyClipPath))
        updatePainterClip(st);
}

void ArtVGPaintEngine::updatePainterClip(const QPaintEngineState &st)
{
    QRegion newClip;
    QRegion devClip;

    if (st.state() & QPaintEngine::DirtyClipRegion) {
        newClip = st.clipRegion();
    } else if (st.state() & QPaintEngine::DirtyClipPath) {
        const QPainterPath p = st.clipPath();
        if (!p.isEmpty())
            newClip = QRegion(p.toFillPolygon().toPolygon());
    }
    // The clip arrives in the coordinate system in effect when Qt
    // synchronised it (widget-local logical), and st.transform() at
    // this point is the transform the clip was defined under -- map it
    // to device space NOW and store the result. Re-mapping later (at
    // draw/flush time) would apply whatever user translations/rotations
    // the paint event added since (e.g. the translate(center) in a
    // RotateLabel) and shift the clip off the widget.
    devClip = st.transform().map(newClip);
    switch (st.clipOperation()) {
    case Qt::NoClip:
        m_painterClip = QRegion();
        break;
    case Qt::ReplaceClip:
        m_painterClip = devClip;
        break;
    case Qt::IntersectClip:
        m_painterClip &= devClip;
        break;
    }

    if (!m_painterClip.isEmpty()) {
        const QRect lr = newClip.boundingRect();
        const QRect dr = m_painterClip.boundingRect();
        qdisplay_debug("ArtVG clipSync #%d op=%d lgc=(%d,%d %dx%d) dev=(%d,%d %dx%d)",
                     m_cycleId, (int)st.clipOperation(),
                     lr.x(), lr.y(), lr.width(), lr.height(),
                     dr.x(), dr.y(), dr.width(), dr.height());
    }
}

QRegion ArtVGPaintEngine::effectiveClip() const
{
    // An empty systemClip means "no window-system clip" (the whole
    // backing store is visible), not "nothing is visible". Substitute
    // the full buffer so an empty result unambiguously means the op is
    // completely clipped away and must be dropped.
    QRegion clip = systemClip();  // device (window) coordinates
    if (clip.isEmpty())
        clip = QRegion(0, 0, m_dstSize.width(), m_dstSize.height());
    if (!m_painterClip.isEmpty()) {
        // m_painterClip was already mapped to device coordinates when
        // the clip was received (updatePainterClip); the state
        // transform at draw/flush time is NOT the one the clip was
        // defined under and must not be applied here.
        clip &= m_painterClip;
    }
    return clip;
}

// Shared by drawImage/drawPixmap once the source DMA-BUF has been resolved.
void ArtVGPaintEngine::drawImageCommon(const QRectF &r, const QRectF &sr,
                                       int srcFd, int srcStride,
                                       const QSize &srcSize,
                                       QImage::Format srcFormat,
                                       const QImage &fallbackImg)
{
    QDISP_PERF_TIMER(drawTimer, m_perf.drawNs);
    const QTransform &t = state->transform();
    bool isRotate = isPureRotate(t);
    // Qt reports TxProject for any non-zero m13/m23, so this also catches
    // the arithmetic residue a pure affine chain can leave behind; the
    // extra LUT build is harmless, the mapping is the same either way.
    const bool projective = (t.type() & QTransform::TxProject);
    QImage img = fallbackImg;
    BltOp op;
    QRectF deviceRect;

    qdisplay_debug("drawImg r=(%.0f,%.0f %.0fx%.0f) sr=(%.0f,%.0f) t=%d(%.1f,%.1f) rot=%d proj=%d",
                 r.x(), r.y(), r.width(), r.height(),
                 sr.x(), sr.y(), (int)t.type(), t.dx(), t.dy(), isRotate,
                 projective);

    // A quad crossing the projection plane (w <= near clip somewhere on
    // the source rect) has no finite mapping: the raster engine clamps w
    // and draws it, while the LUT would overflow and fail to allocate.
    // Same criterion as Qt's raster engine, so both paths agree on what
    // is drawable.
    if (projective && needsPerspectiveClipping(r, t)) {
        qdisplay_debug("drawImage: quad crosses the projection plane, CPU fallback");
        QDISP_PERF(m_perf.crossOps++);
        // Both ends of this are diagnostics, so both go behind the switch:
        // an unconditional qdisp_now_ns() would keep its clock_gettime
        // call in the binary, a library call the compiler cannot drop.
#ifdef QDISP_PERF_ENABLE
        const int64_t crossT0 = qdisp_now_ns();
#endif
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
#ifdef QDISP_PERF_ENABLE
        if (qdisp_perf_trace() > 0) {
            const QRect dr = r.toAlignedRect();
            qDebug("[VG] c%d draw image dst=(%d,%d %dx%d) cpu:crossing  %.2f ms",
                   m_cycleId, dr.x(), dr.y(), dr.width(), dr.height(),
                   (qdisp_now_ns() - crossT0) / 1e6);
        }
#endif
        return;
    }

    if (projective && !qdisplay_projective_enabled()) {
        qdisplay_debug("drawImage: projective disabled, CPU fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    // A Source blit reaches the flush paths only as an opaque copy.
    const QPainter::CompositionMode cm = state->compositionMode();
    if (cm != QPainter::CompositionMode_SourceOver
        && !qdisplay_source_is_opaque_copy(cm, srcFormat, state->opacity())) {
        qdisplay_debug("drawImage: composition mode fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    if (srcFormat == QImage::Format_ARGB32_Premultiplied) {
        qdisplay_debug("drawImage: Format_ARGB32_Premultiplied fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    op.srcFd = srcFd;
    op.srcStride = srcStride;
    op.srcRect = sr.toAlignedRect();
    op.srcSize = srcSize;
    op.srcFormat = srcFormat;
    op.opacity = state->opacity();
    op.fallbackImg = fallbackImg;

    // Resolve the source physical address at record time and hand it to
    // the lib through MPP_PHY_ADDR buffers: no artvg_add_dma_fd
    // registration is needed (the lib's FD mode would look the fd up in
    // its internal table and reject unregistered fds).
    if (!getDmaPhy(srcFd, &op.srcPhy)) {
        qdisplay_debug("drawImage: get src phy addr failed, CPU fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    // Map the logical rect to device space through the full transform.
    // mapRect == translated for pure translations (the common widget
    // case) and also covers scale-only transforms, which toWindow()
    // skipped (it returned the untransformed rect for anything beyond
    // TxTranslate, misplacing images drawn under a QPainter::scale()).
    deviceRect = t.mapRect(r);
    // 1:1 copy without rotation: artvg_blit. Scaled or rotated: artvg_affine.
    // A projective matrix must not take the blit shortcut even when the
    // mapped bounding box happens to match the source size: artvg_blit
    // has no perspective and would silently drop it. The same goes for a
    // mirrored transform -- its bounding box matches too, but the engine
    // never programs blit_ctl.mirror, so the copy would come out
    // unflipped; artvg_affine carries the sign in its matrix.
    //
    // A whole-pixel destination is required too: artvg_blit pairs the
    // aligned dst crop with the src crop, so a fractional origin/extent is
    // shifted or rejected. artvg_affine carries the sub-pixel offset.
    const QRect alignedDst = deviceRect.toAlignedRect();
    const bool onPixelGrid = qFuzzyIsNull(deviceRect.x() - alignedDst.x())
                          && qFuzzyIsNull(deviceRect.y() - alignedDst.y())
                          && qFuzzyIsNull(deviceRect.width() - alignedDst.width())
                          && qFuzzyIsNull(deviceRect.height() - alignedDst.height());
    if (!projective && !isRotate && t.determinant() > 0 && onPixelGrid
        && alignedDst.size() == op.srcRect.size()) {
        op.type = OpBlit;
        op.dstRect = deviceRect;
        appendClipped(op);
        return;
    }

    op.type = OpTransform;
    op.projective = projective;
    op.logicRect = r;
    op.dstRect = deviceRect;
    op.transform = t;
    // artvg_affine clips to a single dst crop; a multi-rect system clip
    // cannot be expressed, go through the CPU path instead.
    if (!appendClippedSingle(op)) {
        qdisplay_debug("opTransform: multi-rect clip, CPU fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
    }
}

void ArtVGPaintEngine::drawPixmap(const QRectF &r, const QPixmap &pm,
                                  const QRectF &sr)
{
    // Check for DMA-BUF backed pixmap (QDisplayPlatformPixmap)
    QPlatformPixmap *platPm = pm.handle();
    QImage pmImg;
    if (platPm && platPm->classId() == QDisplayPlatformPixmap::QDisplayPixmapClass) {
        auto *aicPm = static_cast<QDisplayPlatformPixmap *>(platPm);
        qdisplay_debug("drawPixmap: QDisplayPixmapClass hasDmaBuf=%d dmaFormat=%d",
                     aicPm->hasDmaBuf(), (int)aicPm->dmaFormat());
        if (aicPm->hasDmaBuf() &&
            aicPm->dmaFormat() != QImage::Format_ARGB32_Premultiplied) {
            drawImageCommon(r, sr, aicPm->dmaBufFd(), aicPm->dmaStride(),
                            aicPm->dmaSize(), aicPm->dmaFormat(),
                            pm.toImage());
            return;
        }
    }

    // Fallback: raster painter
    pmImg = pm.toImage();
    paintFallback("pixmap", [&](QPainter &p) { p.drawImage(r, pmImg, sr); }, false);
}

void ArtVGPaintEngine::drawImage(const QRectF &r, const QImage &img,
                                 const QRectF &sr,
                                 Qt::ImageConversionFlags flags)
{
    Q_UNUSED(flags)

    // Check for DMA-BUF backed QImage from aicimage decode
    bool ok = false;
    quintptr origAddr = img.text(QStringLiteral("AicDmaBufAddr")).toULongLong(&ok);
    int srcFd;
    const bool tagged = ok
        && origAddr == reinterpret_cast<quintptr>(img.constBits());
    // Probe: the transform Qt handed over (type 5 = TxProject means Qt
    // let the perspective through instead of emulating it with a brush),
    // and whether the source still carries the aicimage DMA-BUF tag.
    qdisplay_debug("drawImage: t.type=%d affine=%d %dx%d fmt=%d tag=%d "
                   "addr=%llx bits=%llx",
                   (int)state->transform().type(),
                   (int)state->transform().isAffine(),
                   img.width(), img.height(), (int)img.format(), (int)tagged,
                   (unsigned long long)origAddr,
                   (unsigned long long)reinterpret_cast<quintptr>(img.constBits()));
    if (!tagged) {
        qdisplay_debug("drawImage: AicDmaBufAddr fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }
    srcFd = img.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
    if (!ok || srcFd < 0) {
        qdisplay_debug("drawImage: AicDmaBuf fallback");
        paintFallback("image", [&](QPainter &p) { p.drawImage(r, img, sr); }, false);
        return;
    }

    drawImageCommon(r, sr, srcFd, img.bytesPerLine(), img.size(),
                    img.format(), img);
}

// Returns true if the hardware fillrect can safely handle this state.
//
// CompositionMode_Source is the root widget's background fill. With the
// blend stage off the color register carries 0xAARRGGBB and all four bytes
// land in the destination, so it costs neither a blend nor a destination
// read; the painter opacity only scales that alpha byte, for a solid color
// at least. A gradient would have to scale every stop, so it needs the
// painter to be opaque.
static bool canFillHardware(const QPaintEngineState *s)
{
    const QBrush &brush = s->brush();
    const QPainter::CompositionMode cm = s->compositionMode();
    const bool solid = (brush.style() == Qt::SolidPattern);
    const bool linear = (brush.style() == Qt::LinearGradientPattern
                         && brush.gradient()
                         && brush.gradient()->type() == QGradient::LinearGradient);

    if (!solid && !linear)
        return false;
    if (cm == QPainter::CompositionMode_SourceOver)
        return true;
    if (cm != QPainter::CompositionMode_Source)
        return false;
    return solid || s->opacity() >= 1.0;
}

void ArtVGPaintEngine::drawRects(const QRectF *rects, int rectCount)
{
    // PrimitiveTransform is declared, so Qt hands rects over in logical
    // coordinates and the engine applies state->transform() itself (Qt
    // no longer pre-translates them). A translate/scale-only transform
    // maps to axis-aligned device rects that the HW crop can express;
    // rotation/shear/projection would need a rotated target, so
    // rasterize those with the full state + transform.
    const QTransform &t = state->transform();
    const QGradient *g = state->brush().gradient();
    // Recorded on both fills below, solid and gradient alike.
    const bool srcCopy = (state->compositionMode()
                          == QPainter::CompositionMode_Source);
    QColor color;
    BltOp op;

    if (rectCount <= 0)
        return;

    if (t.type() > QTransform::TxScale) {
        paintFallback("rects", [&](QPainter &p) { p.drawRects(rects, rectCount); });
        return;
    }

    // Declaring BrushStroke/LinearGradientFill/AlphaBlend makes Qt hand
    // drawRect/drawPath over directly instead of rasterizing them
    // offscreen (draw_helper). The hardware path fills only: a non-NoPen
    // state also wants its stroke, so rasterize it with full state.
    if (state->pen().style() != Qt::NoPen) {
        paintFallback("rects", [&](QPainter &p) {
            p.drawRects(rects, rectCount);
        });
        return;
    }

    if (!canFillHardware(state)) {
        qdisplay_debug("drawRects #%d: fallback compos=%d brushStyle=%d alpha=%d",
                     m_cycleId, (int)state->compositionMode(),
                     (int)state->brush().style(), state->brush().color().alpha());
        paintFallback("rects", [&](QPainter &p) {
            p.setPen(Qt::NoPen);
            p.setBrush(state->brush());
            p.drawRects(rects, rectCount);
        });
        return;
    }

    if (state->brush().style() == Qt::LinearGradientPattern && g) {
        const QLinearGradient *lg = static_cast<const QLinearGradient *>(g);
        if (lg->coordinateMode() != QGradient::LogicalMode
            || lg->stops().size() > VLC_MAX_GRADIENT_STOPS) {
            paintFallback("rects", [&](QPainter &p) {
                p.setPen(Qt::NoPen);
                p.setBrush(state->brush());
                p.drawRects(rects, rectCount);
            });
            return;
        }
        for (int i = 0; i < rectCount; i++) {
            op.type = OpGradient;
            // Logical rect -> device via the current transform. The
            // gradient points are logical too and get the same mapping.
            op.dstRect = t.mapRect(rects[i]);
            op.gradStart = state->transform().map(lg->start());
            op.gradEnd = state->transform().map(lg->finalStop());
            op.gradStops = lg->stops();
            op.gradSpread = lg->spread();
            op.opacity = state->opacity();
            op.srcCopy = srcCopy;
            appendClipped(op);
        }
        return;
    }

    color = state->brush().color();
    for (int i = 0; i < rectCount; i++) {
        op.type = OpFill;
        op.dstRect = t.mapRect(rects[i]);
        op.fillColor = color;
        op.opacity = state->opacity();
        op.srcCopy = srcCopy;
        appendClipped(op);
    }
}

void ArtVGPaintEngine::drawRects(const QRect *rects, int rectCount)
{
    // Same conventions as the QRectF overload (PrimitiveTransform
    // declared: logical rects, translate/scale-only map to HW).
    const QTransform &t = state->transform();
    const QGradient *g = state->brush().gradient();
    const bool srcCopy = (state->compositionMode()
                          == QPainter::CompositionMode_Source);
    QColor color;
    BltOp op;

    if (rectCount <= 0)
        return;

    if (t.type() > QTransform::TxScale) {
        paintFallback("rects", [&](QPainter &p) { p.drawRects(rects, rectCount); });
        return;
    }

    // See the QRectF overload: declared features bypass Qt's offscreen
    // emulation, so stroke requests must fall back with full state.
    if (state->pen().style() != Qt::NoPen) {
        paintFallback("rects", [&](QPainter &p) {
            p.drawRects(rects, rectCount);
        });
        return;
    }

    if (!canFillHardware(state)) {
        paintFallback("rects", [&](QPainter &p) {
            p.setPen(Qt::NoPen);
            p.setBrush(state->brush());
            p.drawRects(rects, rectCount);
        });
        return;
    }

    if (state->brush().style() == Qt::LinearGradientPattern && g) {
        const QLinearGradient *lg = static_cast<const QLinearGradient *>(g);
        if (lg->coordinateMode() != QGradient::LogicalMode
            || lg->stops().size() > VLC_MAX_GRADIENT_STOPS) {
            paintFallback("rects", [&](QPainter &p) {
                p.setPen(Qt::NoPen);
                p.setBrush(state->brush());
                p.drawRects(rects, rectCount);
            });
            return;
        }
        for (int i = 0; i < rectCount; i++) {
            op.type = OpGradient;
            op.dstRect = t.mapRect(QRectF(rects[i]));
            op.gradStart = state->transform().map(lg->start());
            op.gradEnd = state->transform().map(lg->finalStop());
            op.gradStops = lg->stops();
            op.gradSpread = lg->spread();
            op.opacity = state->opacity();
            op.srcCopy = srcCopy;
            appendClipped(op);
        }
        return;
    }

    color = state->brush().color();
    for (int i = 0; i < rectCount; i++) {
        op.type = OpFill;
        op.dstRect = t.mapRect(QRectF(rects[i]));
        op.fillColor = color;
        op.opacity = state->opacity();
        op.srcCopy = srcCopy;
        appendClipped(op);
    }
}

// drawPath: with PainterPaths declared, QPainter passes the path as-is in
// logical coordinates; the matrix application is the engine's job.
void ArtVGPaintEngine::drawPath(const QPainterPath &path)
{
    // With BrushStroke declared, Qt no longer rasterizes stroked paths
    // offscreen; artvg_draw_path fills only, so strokes fall back with
    // the full pen/brush state.
    const QGradient *g = state->brush().gradient();
    BltOp op;

    if (qdisplay_path_cpu_mode()) {
        qdisplay_debug("drawPath: forced CPU raster");
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
        return;
    }

    if (state->pen().style() != Qt::NoPen) {
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
        return;
    }
    if (state->compositionMode() != QPainter::CompositionMode_SourceOver) {
        qdisplay_debug("drawPath: composition mode fallback");
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
        return;
    }
    if (state->transform().type() & QTransform::TxProject) {
        qdisplay_debug("drawPath: TxProject fallback");
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
        return;
    }

    if (state->brush().style() == Qt::LinearGradientPattern && g) {
        const QLinearGradient *lg = static_cast<const QLinearGradient *>(g);
        if (lg->coordinateMode() != QGradient::LogicalMode
            || lg->stops().size() > VLC_MAX_GRADIENT_STOPS) {
            qdisplay_debug("drawPath: gradient fallback");
            paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
            return;
        }
    } else if (state->brush().style() != Qt::SolidPattern) {
        qdisplay_debug("drawPath: brush fallback style=%d",
                     (int)state->brush().style());
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
        return;
    }

    op.type = OpPath;
    op.path = path;  // value copy, rendered at flush time
    op.transform = state->transform();
    op.fillRule = path.fillRule();
    op.brush = state->brush();
    op.opacity = state->opacity();
    if (g) {
        // draw_path does not map the gradient through the matrix (only
        // the path vertices), so the points must be in device space.
        const QLinearGradient *lg = static_cast<const QLinearGradient *>(g);
        op.gradStart = state->transform().map(lg->start());
        op.gradEnd = state->transform().map(lg->finalStop());
        op.gradStops = lg->stops();
        op.gradSpread = lg->spread();
    }
    op.fillColor = state->brush().color();
    op.dstRect = state->transform().mapRect(path.boundingRect());

    if (!appendClippedSingle(op)) {
        qdisplay_debug("drawPath: multi-rect clip fallback");
        paintFallback("path", [&](QPainter &p) { p.drawPath(path); });
    }
}

// drawLines/drawPoints/drawPolygon/drawEllipse/drawTextItem: raster
// path. PrimitiveTransform is declared, so Qt hands all of these over
// in logical coordinates; paintFallback applies state->transform().
void ArtVGPaintEngine::drawLines(const QLineF *lines, int count)
{
    paintFallback("lines", [&](QPainter &p) { p.drawLines(lines, count); });
}

void ArtVGPaintEngine::drawLines(const QLine *lines, int count)
{
    paintFallback("lines", [&](QPainter &p) { p.drawLines(lines, count); });
}

void ArtVGPaintEngine::drawPoints(const QPointF *points, int count)
{
    paintFallback("points", [&](QPainter &p) { p.drawPoints(points, count); });
}

void ArtVGPaintEngine::drawPoints(const QPoint *points, int count)
{
    paintFallback("points", [&](QPainter &p) { p.drawPoints(points, count); });
}

void ArtVGPaintEngine::drawPolygon(const QPointF *points, int count,
                                   PolygonDrawMode mode)
{
    paintFallback("polygon", [&](QPainter &p) {
        p.drawPolygon(points, count, toFillRule(mode));
    });
}

void ArtVGPaintEngine::drawPolygon(const QPoint *points, int count,
                                   PolygonDrawMode mode)
{
    paintFallback("polygon", [&](QPainter &p) {
        p.drawPolygon(points, count, toFillRule(mode));
    });
}

// drawTextItem: QPainter does not apply PrimitiveTransform emulation
// (qpainter.cpp:6575), position is in logical coordinates.
void ArtVGPaintEngine::drawTextItem(const QPointF &pos, const QTextItem &ti)
{
    paintFallback("text", [&](QPainter &p) { p.drawTextItem(pos, ti); });
}

void ArtVGPaintEngine::drawEllipse(const QRectF &r)
{
    paintFallback("ellipse", [&](QPainter &p) { p.drawEllipse(r); });
}

void ArtVGPaintEngine::drawEllipse(const QRect &r)
{
    paintFallback("ellipse", [&](QPainter &p) { p.drawEllipse(r); });
}

// --- Private helpers ---

// Clips a BltOp's destination rect against the effective clip region
// (system clip ∩ painter clip, device space), adjusting srcRect
// proportionally for OpBlit. Produces multiple BltOps if the destination
// falls across multiple clip rects. The clip is snapshotted into
// devClip: fallback painting at flush time needs it, and the state
// transform is only valid while this op is being recorded.
void ArtVGPaintEngine::appendClipped(const BltOp &op)
{
    QRegion clip = effectiveClip();
    if (clip.isEmpty())
        return;  // completely clipped away, nothing to paint

    if (op.type == OpFill) {
        // Solid fill: splitting into clip rects is harmless.
        QRegion fill(QRegion(op.dstRect.toAlignedRect()) & clip);
        for (const QRect &cr : fill.rects()) {
            BltOp clipped = op;
            clipped.devClip = clip;
            clipped.dstRect = QRectF(cr);
            m_pending.append(clipped);
        }
    } else if (op.type == OpGradient) {
        // A gradient must stay contiguous: its start/end points span the
        // whole rect and the hardware evaluates them relative to the dst
        // crop origin, so per-rect splits would restart the gradient in
        // every fragment. A single HW crop also cannot skip occlusion
        // holes: on a partial repaint the system clip of a widget that
        // overlaps an opaque sibling below it is fragmented (the
        // covered rows are carved out — Qt never repaints them), and
        // painting the bounding box fills those rows with gradient that
        // nothing covers back up. CPU fallback clips to the exact
        // region and paints only the visible fragments.
        QRect dst = op.dstRect.toAlignedRect() & clip.boundingRect();
        if (clip.rectCount() > 1) {
            qdisplay_debug("gradient: fragmented clip (%d rects), CPU fallback",
                         clip.rectCount());
            // devClip is snapshotted into the pending copy by the
            // non-fallback branch below; the op handed in from drawRects
            // still has an empty devClip, and fallbackPaintOp skips the
            // clip when it is empty — painting the full rect would fill
            // the occlusion holes again.
            BltOp fb = op;
            fb.devClip = clip;
            fallbackPaintOp(fb, CpuPath::FragmentedClip);
            return;
        }
        if (!dst.isEmpty()) {
            BltOp clipped = op;
            clipped.devClip = clip;
            clipped.dstRect = QRectF(dst);
            m_pending.append(clipped);
        }
    } else {
        // OpBlit: dstRect may need proportional srcRect adjustment
        QRect dst = op.dstRect.toAlignedRect();
        QRegion visible(QRegion(dst) & clip);
        // Scale by the aligned size: the src crop is aligned too, and the
        // fractional size can round it one pixel wider than the image.
        QSizeF dstSize(dst.width(), dst.height());
        QSizeF srcSize = op.srcRect.size();
        for (const QRect &cr : visible.rects()) {
            BltOp clipped = op;
            clipped.devClip = clip;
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

// OpTransform/OpPath: artvg_affine/draw_path clip to a single dst crop.
// Returns false if the effective clip needs more than one rect (caller
// falls back to the CPU raster path). The dirty region is intentionally
// NOT used as a clip: painting outside it is harmless because flush()
// only copies the dirty region to the framebuffer.
bool ArtVGPaintEngine::appendClippedSingle(const BltOp &op)
{
    QRegion clip = effectiveClip();
    QRect dst;
    BltOp clipped;

    if (clip.rectCount() > 1)
        return false;
    if (clip.isEmpty())
        return true;  // completely clipped away, nothing to paint
    dst = op.dstRect.toAlignedRect() & clip.boundingRect();
    if (dst.isEmpty())
        return true;  // fully clipped, nothing to paint
    clipped = op;
    clipped.devClip = clip;
    clipped.dstRect = QRectF(dst);
    m_pending.append(clipped);
    return true;
}

void ArtVGPaintEngine::flushPending()
{
    if (m_pending.isEmpty())
        return;
    if (!m_vg || m_dstImageFd < 0 || !m_dstPhyOk) {
        // Hardware unavailable: engine->init() was reset, the caller
        // already handles the CPU-only fallback via paintDevice().
        m_pending.clear();
        return;
    }

    flushToDst(m_pending);
    m_pending.clear();
}

// One debug line per op: the final dst after clipping, and the device clip
// snapshot the CPU fallback honors.
void ArtVGPaintEngine::logFlushOp(const BltOp &op, bool cpuMode) const
{
#if QDISPLAY_DEBUG_ENABLE
    const QRect dr = op.dstRect.toAlignedRect();
    const QRect cr = op.devClip.isEmpty()
                   ? QRect() : op.devClip.boundingRect();
    qdisplay_debug("ArtVG flushOp #%d type=%d dst=(%d,%d %dx%d) devClip=(%d,%d %dx%d) cpu=%d",
                 m_cycleId, (int)op.type,
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 cr.x(), cr.y(), cr.width(), cr.height(), cpuMode);
#else
    Q_UNUSED(op);
    Q_UNUSED(cpuMode);
#endif
}

void ArtVGPaintEngine::flushToDst(const QVector<BltOp> &ops)
{
    QRect bufRect(0, 0, m_dstSize.width(), m_dstSize.height());
    QDISP_PERF_TIMER(flushTimer, m_perf.flushNs);
#ifdef QDISP_PERF_ENABLE
    // Counted here, added to the totals at the end: an op belongs in them
    // only if the batch carrying it is submitted, which is known there.
    int batchHwOps = 0;
#endif

    // CPU fallback writes are synced where they were painted, so what is
    // left for the batch is only what skipped that path. That still has to
    // reach memory before a hardware command touches the same lines: the
    // hardware does not see CPU cache dirt, and a later writeback of those
    // stale lines would undo its output.
    flushCpuWritesPending();

    // LUTs of the previous batch: it ended with a completed wait, so the
    // hardware is done sampling them.
    releaseLuts();

    for (int i = 0; i < ops.size(); i++) {
        const BltOp &op = ops[i];
        bool cpuMode = false;
        switch (op.type) {
        case OpFill:
        case OpGradient:
        case OpBlit:
            // Tiny ops cost more to set up than to rasterize.
            cpuMode = op.dstRect.width() < 4 || op.dstRect.height() < 4;
            break;
        default:
            break;
        }

        logFlushOp(op, cpuMode);

#ifdef QDISP_PERF_ENABLE
        // Every op starts on the hardware path; fallbackPaintOp() marks it
        // otherwise, and both the trace and the totals read that mark.
        m_perf.opCpuPath = CpuPath::None;
        const int traceLevel = qdisp_perf_trace();
        const int64_t opT0 = traceLevel ? qdisp_now_ns() : 0;
#endif

        if (cpuMode) {
            fallbackPaintOp(op, CpuPath::Tiny);
        } else {
            // OpBlit/OpTransform sources were resolved to physical
            // addresses when the op was recorded (drawImageCommon);
            // nothing to check here.
            switch (op.type) {
            case OpFill:
                flushFill(op, bufRect);
                break;
            case OpGradient:
                flushGradient(op, bufRect);
                break;
            case OpBlit:
                flushBlit(op, bufRect);
                break;
            case OpTransform:
                flushTransform(op, bufRect);
                break;
            case OpPath:
                flushPath(op, bufRect);
                break;
            }
            // A flush function can still fall back for a reason of its
            // own (a rejected LUT, a failed artvg_ call), and
            // fallbackPaintOp has counted that one already.
#ifdef QDISP_PERF_ENABLE
            if (m_perf.opCpuPath == CpuPath::None)
                batchHwOps++;
#endif
        }

#ifdef QDISP_PERF_ENABLE
        if (traceLevel) {
            const int64_t buildNs = qdisp_now_ns() - opT0;
            // Draining here is what gives the line its own hardware time --
            // isolated, not what a task costs inside a batch -- and it is
            // also what keeps the batch from running as one. Level 1
            // reports without paying for that.
            int64_t hwNs = -1;
            if (traceLevel > 1 && m_perf.opCpuPath == CpuPath::None) {
                syncSubmittedHw(&hwNs);
                m_perf.hwDrainNs += hwNs;
            }
            recordOp(op, buildNs, hwNs);
        }
#endif
    }

    // Run the batch to completion before returning rather than letting it
    // run on alongside the next widget's recording: nothing is held back
    // for a later batch, so the ops -- and the source images they
    // reference -- are released as soon as this function returns.
    //
    // Through the pointer form: this wait belongs in flushNs, not in
    // syncNs, which accounts for what the CPU fallbacks cost.
    int64_t batchNs = 0;
    const artvg_error_t flushErr = syncSubmittedHw(&batchNs);
    if (flushErr != ARTVG_SUCCESS) {
        // Nothing was submitted. Its CPU fallbacks did run, though, so
        // they keep their place in the totals.
        qdisplay_debug("ArtVG flushToDst: artvg_flush failed err=%d", flushErr);
    } else {
        QDISP_PERF(m_perf.hwOps += batchHwOps);
    }
}

// The CPU fallbacks call this before writing, so that no hardware command
// still running can overwrite their pixels (see flushCpuWrites).
artvg_error_t ArtVGPaintEngine::syncSubmittedHw(int64_t *hwNs)
{
    if (!m_vg)
        return ARTVG_SUCCESS;
    // Into a local: the members the diagnostics use do not exist in a
    // build without them, and this function still has to work there.
    int64_t waitNs = 0;
    QDispPerf waitTimer(&waitNs);
    // Nothing pending makes the flush a no-op and the wait return at once.
    const artvg_error_t err = artvg_flush(m_vg);
    if (err == ARTVG_SUCCESS)
        artvg_wait_finish(m_vg);
    waitTimer.stop();
#ifdef QDISP_PERF_ENABLE
    m_lastSyncNs = waitNs;
    if (hwNs)
        *hwNs = waitNs;
    else
        m_perf.syncNs += waitNs;
#else
    Q_UNUSED(hwNs);
#endif
    return err;
}

// CPU-raster fallback for a single op, run at flush time. dstRect was
// already clipped to the effective clip when the op was recorded;
// devClip is that same clip snapshotted then, needed because a
// transformed shape (OpTransform/OpPath) can paint outside its dst
// crop. The clip must be set while the painter is still untransformed:
// QPainter interprets the region in the coordinate system active when
// setClipRegion is called.
void ArtVGPaintEngine::fallbackPaintOp(const BltOp &op, CpuPath why)
{
    QImage *fb = fallbackImage();
    QRect flushRect;
    QPainter p;

    // The whole cost and its three parts, into locals: what they end up
    // in is a member of the diagnostics struct, which a build without
    // them does not have.
    int64_t totalNs = 0;
    int64_t syncNs = 0;
    int64_t rasterNs = 0;
    int64_t flushNs = 0;
    QDispPerf totalTimer(&totalNs);

    // Recorded before the early return: the trace still has to name the
    // path this op took, even if the rasterization cannot run.
    QDISP_PERF(m_perf.opCpuPath = why);
#ifndef QDISP_PERF_ENABLE
    Q_UNUSED(why);   // the call sites still spell the reason, for the record
#endif

    if (!fb)
        return;

    QDISP_PERF(m_perf.countCpuOp(why));
    QDispPerf syncTimer(&syncNs);
    // Let hardware ops queued before this one finish first, or they
    // would asynchronously overwrite the pixels this fallback draws (or
    // leave the cache lines its sync is about to cover in flux).
    syncSubmittedHw();
    syncTimer.stop();
    QDispPerf rasterTimer(&rasterNs);
    p.begin(fb);
    // The op's own mode: a Source fill that lands here (tiny, or a failed
    // hardware call) still has to replace the destination, alpha included.
    const QPainter::CompositionMode cm =
        op.srcCopy ? QPainter::CompositionMode_Source
                   : QPainter::CompositionMode_SourceOver;
    p.setCompositionMode(cm);
    p.setOpacity(op.opacity);
    // The clip must be set while the painter is still untransformed:
    // QPainter freezes the region in device coordinates at set time
    // (clipPath()/clipRegion() map through the matrix in effect when the
    // clip was set), so the device-space snapshot applies regardless of
    // the transform used for the drawing below. devClip is that
    // snapshot, taken when the op was recorded (the state transform is
    // only correct then). Without it a transformed fallback (rotation /
    // path) could paint outside the region Qt asked for.
    if (!op.devClip.isEmpty())
        p.setClipRegion(op.devClip);
    switch (op.type) {
    case OpFill:
        p.fillRect(op.dstRect, op.fillColor);
        break;
    case OpGradient: {
        QLinearGradient lg(op.gradStart, op.gradEnd);
        lg.setStops(op.gradStops);
        lg.setSpread(op.gradSpread);
        p.setPen(Qt::NoPen);
        p.setBrush(QBrush(lg));
        p.drawRect(op.dstRect);
        break;
    }
    case OpTransform:
        // dstRect is the transformed bounding box; the matrix must be
        // applied or rotation/scale is lost.
        p.setTransform(op.transform);
        p.drawImage(op.logicRect, op.fallbackImg, QRectF(op.srcRect));
        break;
    case OpPath:
        p.setPen(Qt::NoPen);
        p.setBrush(op.brush);
        p.setTransform(op.transform);
        p.drawPath(op.path);
        break;
    default:  // OpBlit
        p.drawImage(op.dstRect, op.fallbackImg, QRectF(op.srcRect));
        break;
    }
    p.end();
    rasterTimer.stop();
    // Make the fallback visible to the hardware before any command below
    // is emitted (see flushCpuWrites()). Flush the clip range, not just
    // dstRect: a transformed shape can paint outside its dst crop.
    flushRect = op.dstRect.toAlignedRect();
    if (!op.devClip.isEmpty())
        flushRect |= op.devClip.boundingRect();
    flushRect.adjust(-1, -1, 1, 1);
    // On the books first: the sync below clears what it covers.
    m_cpuWrote += flushRect;
    flushCpuWritesTimed(flushRect, &flushNs);
    totalTimer.stop();

#ifdef QDISP_PERF_ENABLE
    m_lastCpuSyncNs = syncNs;
    m_lastCpuRasterNs = rasterNs;
    m_lastCpuFlushNs = flushNs;
    m_perf.cpuNs += totalNs;
#endif
}

// Flushes CPU writes (QPainter fallback) in the given backing store
// rect to memory. Must run before any hardware command that writes the
// same cache lines: the hardware does not see CPU cache dirt, and a
// later writeback of those stale lines -- a sync of an overlapping rect,
// or the dump's -- would put the old copies back over its output.
void ArtVGPaintEngine::flushCpuWrites(const QRect &rect)
{
    QRect r = rect & QRect(0, 0, m_dstSize.width(), m_dstSize.height());

    if (m_dstImageFd < 0 || !m_dstBuf || m_dstStride <= 0)
        return;
    if (r.isEmpty()) {
        // None of the rect lands in the buffer, so there is nothing to
        // sync -- QPainter clips a write to the device away. Drop the note
        // rather than let it drag the next leftover out to the whole
        // buffer (a projective fallback can compute a rect off-screen).
        m_cpuWrote -= rect;
        return;
    }
    QDISP_PERF_TIMER(flushScope, m_perf.cpuFlushNs);
    QDISP_PERF(m_perf.cpuFlushCalls++);
    QDISP_PERF(m_perf.cpuFlushBytes += (int64_t)r.width() * 4 * r.height());
    // On failure the note stays on the books, and flushCpuWritesPending()
    // takes another run at it from a wider rectangle.
    if (dmabuf_sync_rect(m_dstImageFd,
                         (unsigned long)(m_dstBuf +
                                         r.top() * m_dstStride +
                                         r.left() * 4),
                         DMA_BUF_ADDR_VIRT,
                         r.width() * 4, r.height(), m_dstStride,
                         CACHE_FLUSH) == 0)
        m_cpuWrote -= rect;
}

void ArtVGPaintEngine::flushCpuWritesTimed(const QRect &rect, int64_t *ns)
{
    QDispPerf timer(ns);
    flushCpuWrites(rect);
}

void ArtVGPaintEngine::flushCpuWritesPending()
{
    if (m_cpuWrote.isEmpty())
        return;

    const QRect bbox = m_cpuWrote.boundingRect();
#ifdef QDISP_PERF_ENABLE
    // Rare by design -- the per-paint syncs are supposed to leave nothing
    // behind. Name what is in there, so a missed note can be traced.
    qWarning("[VG] leftover cpu writes: bbox=(%d,%d %dx%d) rects=%d dst=%dx%d",
             bbox.x(), bbox.y(), bbox.width(), bbox.height(),
             m_cpuWrote.rectCount(), m_dstSize.width(), m_dstSize.height());
    const QVector<QRect> rects = m_cpuWrote.rects();
    for (const QRect &r : rects)
        qWarning("[VG]   leftover rect (%d,%d %dx%d)",
                 r.x(), r.y(), r.width(), r.height());
#endif

    QDISP_PERF(m_perf.leftoverCalls++);
    QDISP_PERF(m_perf.leftoverBytes += (int64_t)bbox.width() * 4 * bbox.height());
    QDISP_PERF_TIMER(leftoverFlush, m_perf.leftoverNs);
    flushCpuWrites(bbox);
}

#ifdef QDISP_PERF_ENABLE

ArtVGPaintEngine::PerfCounters ArtVGPaintEngine::drainPerfCounters()
{
    const PerfCounters c = m_perf;

    m_perf = PerfCounters();
    return c;
}

// One line per draw task: what it was, where it landed, which path it
// took and what that cost. The cycle id groups the tasks of one widget
// paint. Only in a measuring build (QDISP_PERF_ENABLE).
//
// The cost is reported per kind of task, because the kinds are not
// comparable: a hardware task is charged only for building and queueing
// its commands (execution happens later, when its batch drains), while a
// CPU fallback executes where it is drawn and is charged for the whole
// thing -- and, with the breakdown, for which part of it hurt.
void ArtVGPaintEngine::recordOp(const BltOp &op, int64_t buildNs,
                                int64_t hwNs)
{
    // Either the CPU path fallbackPaintOp() recorded, or the hardware
    // path the op's own type implies. A projective transform that
    // perspectiveIsVisible() turned into an affine one is reported as
    // projective: rare enough that distinguishing it is not worth a
    // member written for every op.
    static const char *const names[] = { "fill", "gradient", "blit",
                                         "transform", "path" };
    const int idx = ++m_opSeq;
    const bool cpu = (m_perf.opCpuPath != CpuPath::None);
    // Only what the op's own name leaves out -- how it reached the CPU,
    // or the projective flavour of a transform -- with its separator.
    char note[24] = "";
    if (cpu)
        snprintf(note, sizeof(note), " %s", cpuPathName(m_perf.opCpuPath));
    else if (op.type == OpTransform && op.projective)
        snprintf(note, sizeof(note), " projective");
    const QRect dr = op.dstRect.toAlignedRect();
    const QRect sr = op.srcRect;
    char buf[256];
    int n;

    if (op.type == OpBlit || op.type == OpTransform || op.type == OpPath)
        n = snprintf(buf, sizeof(buf),
                     "  %-3s c%d #%d %s dst=(%d,%d %dx%d) src=(%d,%d %dx%d)%s",
                     cpu ? "cpu" : "hw", m_cycleId, idx, names[op.type],
                     dr.x(), dr.y(), dr.width(), dr.height(),
                     sr.x(), sr.y(), sr.width(), sr.height(), note);
    else
        n = snprintf(buf, sizeof(buf), "  %-3s c%d #%d %s dst=(%d,%d %dx%d)%s",
                     cpu ? "cpu" : "hw", m_cycleId, idx, names[op.type],
                     dr.x(), dr.y(), dr.width(), dr.height(), note);

    if (cpu) {
        snprintf(buf + n, sizeof(buf) - n,
                 "  total %.2f ms (sync %.2f, raster %.2f, flush %.2f)",
                 buildNs / 1e6, m_lastCpuSyncNs / 1e6,
                 m_lastCpuRasterNs / 1e6, m_lastCpuFlushNs / 1e6);
        m_frameTrace.cpuOps++;
        m_frameTrace.cpuNs += buildNs;
    } else {
        // No hw column when nothing drained this task: the batch it ran in
        // is what the frame's own timing covers.
        if (hwNs >= 0)
            snprintf(buf + n, sizeof(buf) - n, "  build %.2f  hw %.2f ms",
                     buildNs / 1e6, hwNs / 1e6);
        else
            snprintf(buf + n, sizeof(buf) - n, "  build %.2f ms",
                     buildNs / 1e6);
        m_frameTrace.hwNs += hwNs;
        m_frameTrace.hwOps++;
        m_frameTrace.buildNs += buildNs;
    }
    m_frameTrace.lines.append(QByteArray(buf));
}

// `clip` is what gets flushed.
void ArtVGPaintEngine::traceFallback(const char *what, const QRect &clip,
                                     int64_t rasterNs, int64_t flushNs)
{
    if (qdisp_perf_trace() <= 0)
        return;

    const double ms = 1e6;
    const int64_t total = rasterNs + flushNs;
    const int idx = ++m_opSeq;
    char buf[224];
    snprintf(buf, sizeof(buf),
             "  cpu c%d #%d %-8s clip=(%d,%d %dx%d)  total %.2f ms"
             " (raster %.2f, flush %.2f)",
             m_cycleId, idx, what, clip.x(), clip.y(), clip.width(),
             clip.height(), total / ms, rasterNs / ms, flushNs / ms);
    m_frameTrace.lines.append(QByteArray(buf));
    m_frameTrace.cpuOps++;
    m_frameTrace.cpuNs += total;
}

ArtVGPaintEngine::FrameTrace ArtVGPaintEngine::takeFrameTrace()
{
    const FrameTrace t = m_frameTrace;

    m_frameTrace = FrameTrace();
    return t;
}

#endif // QDISP_PERF_ENABLE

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

void ArtVGPaintEngine::flushFill(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    int a = fillEffectiveAlpha(op.fillColor, op.opacity);
    artvg_ctrl_t ctrl = {};
    artvg_gradient_t gradient = {};
    struct mpp_buf dst = {};

    if (dr.isEmpty())
        return;

    // A Source fill keeps the blend off: the register carries all four
    // bytes, alpha included, and the painter opacity only scales that byte.
    // A fully transparent Source clears the region instead of drawing it.
    if (!op.srcCopy && a <= 0)
        return;  // fully transparent SourceOver paints nothing

    if (!op.srcCopy && a < 255) {
        ctrl.alpha_en = 1;
        ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
        ctrl.src_alpha_mode = ARTVG_ALPHA_GLOBAL;
        ctrl.src_global_alpha = a;
    }

    const uint32_t fillColor = op.srcCopy ? sourceFillColor(op.fillColor, a)
                                          : op.fillColor.rgba();

    gradient.count = 1;
    gradient.colors[0] = fillColor;

    dst.buf_type = MPP_PHY_ADDR;
    dst.phy_addr[0] = m_dstPhyAddr;
    dst.fd[0] = m_dstImageFd;
    dst.stride[0] = m_dstStride;
    dst.size = {m_dstSize.width(), m_dstSize.height()};
    dst.format = mpp_format_from_qimage(m_dstFormat);
    dst.crop_en = 1;
    dst.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    // dst is written by the hardware itself; CPU fallbacks flush their
    // own range via flushCpuWrites(), so no per-op flush is needed here.

    qdisplay_debug("ArtVG fill #%d dst=(%d,%d %dx%d) color=0x%08x alpha=%d",
                 m_cycleId, dr.x(), dr.y(), dr.width(), dr.height(),
                 fillColor, a);

    if (artvg_fill_gradient(m_vg, &dst, &ctrl, &gradient) != ARTVG_SUCCESS) {
        qdisplay_debug("fill: artvg_fill_gradient failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::GradientFail);
    }
}

void ArtVGPaintEngine::flushGradient(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    artvg_ctrl_t ctrl = {};
    bool stopOpaque = true;
    int a = qRound(op.opacity * 255);
    artvg_gradient_t gradient = {};
    BltOp rel;
    struct mpp_buf dst = {};

    if (dr.isEmpty())
        return;

    for (int i = 0; i < op.gradStops.size(); i++) {
        if (qAlpha(op.gradStops[i].second.rgba()) < 255) {
            stopOpaque = false;
            break;
        }
    }
    // A gradient fill takes its per-pixel alpha from the LUT, so a
    // semi-transparent stop needs no help here: MIXED = global x pixel
    // alpha picks the stop's alpha and the painter opacity up together.
    // (A vector path is the one that cannot -- its pixel alpha is the
    // coverage mask instead -- which is why flushPath() sends such a
    // gradient to the rasterizer.) Fully opaque gradients keep the fast
    // overwrite path (alpha_en = 0).
    if (!op.srcCopy && (a < 255 || !stopOpaque)) {
        ctrl.alpha_en = 1;
        ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
        ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
        ctrl.src_global_alpha = a;
    }

    // The hardware evaluates gradient start/end relative to the dst
    // crop origin (same convention as artvg_affine), so translate the
    // device-space points by the crop offset for the command. The op
    // keeps its absolute points for the CPU fallback path.
    rel = op;
    rel.gradStart -= QPointF(dr.x(), dr.y());
    rel.gradEnd -= QPointF(dr.x(), dr.y());
    makeGradient(rel, &gradient);

    dst.buf_type = MPP_PHY_ADDR;
    dst.phy_addr[0] = m_dstPhyAddr;
    dst.fd[0] = m_dstImageFd;
    dst.stride[0] = m_dstStride;
    dst.size = {m_dstSize.width(), m_dstSize.height()};
    dst.format = mpp_format_from_qimage(m_dstFormat);
    dst.crop_en = 1;
    dst.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    qdisplay_debug("ArtVG gradient #%d dst=(%d,%d %dx%d) stops=%u grad=(%.0f,%.0f)->(%.0f,%.0f)",
                 m_cycleId, dr.x(), dr.y(), dr.width(), dr.height(),
                 gradient.count,
                 rel.gradStart.x(), rel.gradStart.y(),
                 rel.gradEnd.x(), rel.gradEnd.y());

    // dst is written by the hardware itself; CPU fallbacks flush their
    // own range via flushCpuWrites(), so no per-op flush is needed here.

    if (artvg_fill_gradient(m_vg, &dst, &ctrl, &gradient) != ARTVG_SUCCESS) {
        qdisplay_debug("gradient: artvg_fill_gradient failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::GradientFail);
    }
}

// Common alpha control setup for src-buffer operations (blit/affine).
void ArtVGPaintEngine::flushBlit(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    artvg_ctrl_t ctrl = {};
    artvg_blit_ctl_t blitCtl = {};
    struct mpp_buf src = {};
    struct mpp_buf dst = {};

    if (dr.isEmpty())
        return;

    makeBlendCtrl(op, &ctrl);

    src.buf_type = MPP_PHY_ADDR;
    src.phy_addr[0] = op.srcPhy;
    src.fd[0] = op.srcFd;
    src.stride[0] = op.srcStride;
    src.size = {op.srcSize.width(), op.srcSize.height()};
    src.format = mpp_format_from_qimage(op.srcFormat);
    src.crop_en = 1;
    src.crop = {op.srcRect.x(), op.srcRect.y(),
                op.srcRect.width(), op.srcRect.height()};
    if (src.crop.x + src.crop.width > op.srcSize.width())
        src.crop.width = op.srcSize.width() - src.crop.x;
    if (src.crop.y + src.crop.height > op.srcSize.height())
        src.crop.height = op.srcSize.height() - src.crop.y;

    dst.buf_type = MPP_PHY_ADDR;
    dst.phy_addr[0] = m_dstPhyAddr;
    dst.fd[0] = m_dstImageFd;
    dst.stride[0] = m_dstStride;
    dst.size = {m_dstSize.width(), m_dstSize.height()};
    dst.format = mpp_format_from_qimage(m_dstFormat);
    dst.crop_en = 1;
    dst.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    // Flush the source: it may hold CPU-written pixels (decoded images
    // or CPU fallback) that the hardware would otherwise read stale.
    // The dst is written by the hardware itself, so no flush is needed
    // (CPU fallbacks flush their own range via flushCpuWrites()).
    dmabuf_sync(src.fd[0], CACHE_FLUSH);

    // artvg_blit is a 1:1 copy: src and dst crops must match in size.
    if (src.crop.width != dst.crop.width || src.crop.height != dst.crop.height) {
        qdisplay_debug("blit: size mismatch src=%dx%d dst=%dx%d, CPU fallback",
                     src.crop.width, src.crop.height,
                     dst.crop.width, dst.crop.height);
        fallbackPaintOp(op, CpuPath::BlitFail);
        return;
    }

    qdisplay_debug("ArtVG blit src=(%d,%d %dx%d) dst=(%d,%d %dx%d) fmt=%d alpha=%d",
                 src.crop.x, src.crop.y, src.crop.width, src.crop.height,
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 (int)op.srcFormat, ctrl.alpha_en);

    if (artvg_blit(m_vg, &src, &dst, NULL, &ctrl, &blitCtl) != ARTVG_SUCCESS) {
        qdisplay_debug("blit: artvg_blit failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::BlitFail);
    }
}

void ArtVGPaintEngine::makeBlendCtrl(const BltOp &op, artvg_ctrl_t *ctrl) const
{
    if (op.srcFormat == QImage::Format_ARGB32 || op.opacity != 1.0) {
        ctrl->alpha_en = 1;
        // The library enables SRC_PRE_MUL_EN for an unpremultiplied
        // alpha source; blending then needs the premultiplied form
        // (fs = 1.0, ARTVG_BLEND_SRC_OVER). The default rules
        // (fs = sa) would square the alpha of semi-transparent pixels.
        ctrl->alpha_rules = ARTVG_BLEND_SRC_OVER;
        if (op.srcFormat == QImage::Format_ARGB32) {
            if (op.opacity != 1.0) {
                ctrl->src_alpha_mode = ARTVG_ALPHA_MIXED;
                ctrl->src_global_alpha = qRound(op.opacity * 255);
            } else {
                ctrl->src_alpha_mode = ARTVG_ALPHA_PIXEL;
            }
        } else {
            ctrl->src_alpha_mode = ARTVG_ALPHA_GLOBAL;
            ctrl->src_global_alpha = qRound(op.opacity * 255);
        }
    }
}

void ArtVGPaintEngine::makeTransformBufs(const BltOp &op, const QRect &dr,
                                         struct mpp_buf *src,
                                         struct mpp_buf *dst) const
{
    src->buf_type = MPP_PHY_ADDR;
    src->phy_addr[0] = op.srcPhy;
    src->fd[0] = op.srcFd;
    src->stride[0] = op.srcStride;
    src->size = {op.srcSize.width(), op.srcSize.height()};
    src->format = mpp_format_from_qimage(op.srcFormat);
    src->crop_en = 1;
    src->crop = {op.srcRect.x(), op.srcRect.y(),
                 op.srcRect.width(), op.srcRect.height()};
    if (src->crop.x + src->crop.width > op.srcSize.width())
        src->crop.width = op.srcSize.width() - src->crop.x;
    if (src->crop.y + src->crop.height > op.srcSize.height())
        src->crop.height = op.srcSize.height() - src->crop.y;

    dst->buf_type = MPP_PHY_ADDR;
    dst->phy_addr[0] = m_dstPhyAddr;
    dst->fd[0] = m_dstImageFd;
    dst->stride[0] = m_dstStride;
    dst->size = {m_dstSize.width(), m_dstSize.height()};
    dst->format = mpp_format_from_qimage(m_dstFormat);
    dst->crop_en = 1;
    dst->crop = {dr.x(), dr.y(), dr.width(), dr.height()};
}

// Matrix: map the src crop onto the logical dst rect, then apply the
// painter transform. A QTransform maps a point through the LEFT operand
// first (row-vector convention: p' = p * (a * b) = (p * a) * b), so the
// source-to-logicRect mapping x must sit on the left and the painter
// transform on the right. The old order (op.transform * x) applied the
// painter translation first and let the scale shrink it, shifting the
// whole image off its dst crop.
QTransform ArtVGPaintEngine::transformMatrix(const BltOp &op,
                                             const QRect &dr) const
{
    QTransform x;
    x.translate(op.logicRect.x(), op.logicRect.y());
    x.scale(op.logicRect.width() / op.srcRect.width(),
            op.logicRect.height() / op.srcRect.height());
    x.translate(-op.srcRect.x(), -op.srcRect.y());
    QTransform m = x * op.transform;
    // artvg_affine/projective sample the dst crop in coordinates relative
    // to the crop's top-left corner, not absolute buffer coordinates (the
    // lvgl driver builds its matrix the same way: T(-dst_x, -dst_y) *
    // screen matrix * T(src_x, src_y)). Express the mapping relative to
    // dr, or the inverse-sampling hardware looks up source pixels shifted
    // by the crop origin -- entirely outside the image for a full crop.
    m *= QTransform::fromTranslate(-dr.x(), -dr.y());
    return m;
}

void ArtVGPaintEngine::flushTransform(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    artvg_ctrl_t ctrl = {};
    artvg_transform_edge_t edge = {};
    artvg_matrix_t matrix;
    struct mpp_buf src = {};
    struct mpp_buf dst = {};

    if (dr.isEmpty())
        return;

    QTransform m = transformMatrix(op, dr);

    if (op.projective && perspectiveIsVisible(m, op.srcRect.size())) {
        flushProjective(op, dr, m);
        return;
    }

    // The perspective is not visible (or absent): normalize it away and
    // use the cheaper affine path. Qt sets TxProject for any non-zero
    // m13/m23, including the arithmetic residue a pure affine chain can
    // leave behind.
    if (!qFuzzyIsNull(m.m33() - 1.0))
        m /= m.m33();

    makeBlendCtrl(op, &ctrl);
    makeTransformBufs(op, dr, &src, &dst);
    makeMatrix(m, &matrix);

    edge.fill_en = 0;
    edge.blend_en = 0;
    // Clamp-to-edge, the same mode the projective path uses and the one
    // the antialiased assets are built for: the RGB under a transparent
    // border is edge-extended precisely so that samples just outside the
    // crop carry the right color rather than darkening it. The alpha-only
    // mode leaves that RGB zeroed, which shows up as a dark fringe on
    // semi-transparent edge pixels.
    edge.pad_mode = ARTVG_PAD_MODE_EDGE_REPLICATE;

    qdisplay_debug("ArtVG affine dst=(%d,%d %dx%d) m=[%.3f %.3f %.1f / "
                 "%.3f %.3f %.1f]",
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 matrix.m[0][0], matrix.m[0][1], matrix.m[0][2],
                 matrix.m[1][0], matrix.m[1][1], matrix.m[1][2]);

    // Flush the source: it may hold CPU-written pixels (decoded images
    // or CPU fallback) that the hardware would otherwise read stale.
    dmabuf_sync(src.fd[0], CACHE_FLUSH);

    if (artvg_affine(m_vg, &src, &dst, NULL, &matrix, &ctrl, &edge)
        != ARTVG_SUCCESS) {
        qdisplay_debug("transform: artvg_affine failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::AffineFail);
    }
}

// Hardware projective mapping for one op. artvg_projective_allocate
// derives a lookup table from the inverse of the src->dst matrix, so the
// mapping must be handed over in the forward direction, expressed
// relative to the dst crop like the affine path.
void ArtVGPaintEngine::flushProjective(const BltOp &op, const QRect &dr,
                                       const QTransform &m)
{
    artvg_ctrl_t ctrl = {};
    artvg_transform_edge_t edge = {};
    artvg_matrix_t matrix;
    struct mpp_buf src = {};
    struct mpp_buf dst = {};
    artvg_projective_t *lut;

    // A grid block that straddles the vanishing line cannot be expressed
    // by interpolation: the source coordinate is linear inside a block, so
    // the sweep across the line passes through the whole source rectangle
    // and the hardware draws it as a band outside the quad.  A sample
    // belongs to the face and to the band at once, so no table content can
    // separate them: rasterize on the CPU instead, the only path that gets
    // these pixels right.  See perspectiveIsMonotone for what the criterion
    // is and why it has to be this strict.
    if (!perspectiveIsMonotone(m, dr.size())) {
        qdisplay_debug("projective: vanishing line inside the dst crop, CPU fallback");
        fallbackPaintOp(op, CpuPath::VanishingLine);
        return;
    }

    makeBlendCtrl(op, &ctrl);
    makeTransformBufs(op, dr, &src, &dst);
    makeMatrix(m, &matrix, true);

    // Nothing is filled outside the transformed quad, mirroring the
    // affine path; the pad mode only decides how out-of-crop samples
    // inside the quad are clamped.
    edge.fill_en = 0;
    edge.blend_en = 0;
    edge.pad_mode = ARTVG_PAD_MODE_EDGE_REPLICATE;

    // The LUT grid is indexed in dst-crop-relative coordinates, so dst_w
    // and dst_h must be the crop the hardware writes: a smaller size
    // leaves the right/bottom blocks unsampled.
    // The block size below and kProjectiveLutAlign in perspectiveIsMonotone
    // are the same number by construction: change both or neither.
    // The LUT stores the inverse-mapped source coordinate of every block
    // corner in fixed point, and the library aborts the whole LUT when
    // one sample leaves the mode's range. A foreshortened face puts its
    // horizon -- the dst line where the inverse map goes to infinity --
    // close to the crop, so samples near it blow up: at S16_8 (+-32767
    // source pixels, 1/256 px) that kills a large part of the rotation,
    // while S20_4 reaches +-524287 at 1/16 px, which is still far finer
    // than anything visible. A sample sitting exactly on the horizon is
    // unbounded in any fixed point format, so the CPU fallback below
    // stays as the safety net.
    // CPU work, per grid point, so it is timed on its own.
    QDISP_PERF_TIMER(lutScope, m_perf.lutNs);
    lut = artvg_projective_allocate(m_vg, &matrix, &edge,
                                    ARTVG_PROJECTIVE_LUT_MOD_S20_4,
                                    ARTVG_PROJECTIVE_LUT_BLOCK_16X16,
                                    ARTVG_PROJECTIVE_OUT_BLK_MODE_16X16,
                                    dr.width(), dr.height());
    lutScope.stop();
    if (!lut) {
        // A singular matrix (face exactly edge-on) or LUT coordinates
        // out of range: the library returns NULL for both.
        qdisplay_debug("projective: LUT alloc failed for (%d,%d %dx%d)",
                       dr.x(), dr.y(), dr.width(), dr.height());
        fallbackPaintOp(op, CpuPath::LutAlloc);
        return;
    }
    QDISP_PERF(m_perf.lutCount++);
    m_lutsPending.append(lut);

    qdisplay_debug("ArtVG projective dst=(%d,%d %dx%d) m=[%.3f %.3f %.1f / "
                 "%.3f %.3f %.1f / %.5f %.5f %.3f]",
                 dr.x(), dr.y(), dr.width(), dr.height(),
                 matrix.m[0][0], matrix.m[0][1], matrix.m[0][2],
                 matrix.m[1][0], matrix.m[1][1], matrix.m[1][2],
                 matrix.m[2][0], matrix.m[2][1], matrix.m[2][2]);

    dmabuf_sync(src.fd[0], CACHE_FLUSH);

    // dst == output on purpose: artvg_projective() forwards dst as the
    // output surface, and with blending disabled the library ignores the
    // dst crop entirely -- only the output crop decides where pixels
    // land, so two different crops would change the written region
    // silently.
    if (artvg_projective(m_vg, &src, &dst, &ctrl, lut) != ARTVG_SUCCESS) {
        qdisplay_debug("projective: artvg_projective failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::ProjCall);
    }
}

void ArtVGPaintEngine::flushPath(const BltOp &op, const QRect &bufRect)
{
    QRect dr = op.dstRect.toAlignedRect() & bufRect;
    QPainterPath devPath = op.path;
    artvg_matrix_t matrix;
    artvg_matrix_t *matrixPtr = nullptr;
    artvg_path_t *apath;
    artvg_ctrl_t ctrl = {};
    artvg_gradient_t gradient = {};
    artvg_vector_ctl_t vector = {};
    struct mpp_buf dst = {};

    if (dr.isEmpty())
        return;

    /*
     * A gradient's per-stop alpha has nowhere to go: the hardware reads the
     * LUT for RGB and takes the path's per-pixel alpha from the coverage
     * mask, so an alpha that varies along the gradient never reaches the
     * blend and the path would come out solid. Rasterize it instead.
     */
    for (int i = 0; i < op.gradStops.size(); i++) {
        if (qAlpha(op.gradStops[i].second.rgba()) < 255) {
            qdisplay_debug("path: per-stop alpha, CPU fallback");
            fallbackPaintOp(op, CpuPath::PathStopAlpha);
            return;
        }
    }

    // The vector path reads vertices relative to the dst crop origin in
    // both modes. A pure-translate widget transform is therefore folded
    // into the vertices (device position minus crop origin) and the
    // matrix is left NULL so the identity (non-affine, FUNC_SELECT 3)
    // vector path is used: the affine branch (use_affine) forces
    // TRANS_PAD_MODE_FIXED_COLOR whose fill color register the library
    // never programs, and the stale value (the previous fill color)
    // paints the whole crop as a solid rectangle. Rotated/scaled paths
    // keep the crop-relative affine matrix instead (same convention as
    // flushTransform).
    if (op.transform.type() <= QTransform::TxTranslate) {
        devPath.translate(op.transform.dx() - dr.x(),
                          op.transform.dy() - dr.y());
    } else {
        QTransform m = op.transform;
        m *= QTransform::fromTranslate(-dr.x(), -dr.y());
        makeMatrix(m, &matrix);
        matrixPtr = &matrix;
    }

    apath = artvg_path_allocate(m_vg);
    if (!apath) {
        qdisplay_debug("path: path_allocate failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::PathFail);
        return;
    }
    if (!buildArtvgPath(devPath, apath)) {
        artvg_path_free(m_vg, apath);
        qdisplay_debug("path: build failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::PathFail);
        return;
    }

    // A vector path takes its per-pixel alpha from the A8 coverage mask,
    // not from the fill color register, so a solid color's own alpha has
    // to ride in the global factor: MIXED is global x pixel alpha, and
    // Qt's effective alpha is coverage x color alpha. A gradient's per-stop
    // alpha has no such route -- the LUT it lands in is read for RGB only --
    // so one that is not fully opaque was sent to the rasterizer above.
    // Blending must stay on either way -- with alpha_en = 0 the mask is
    // dropped and the whole crop comes out in the fill color.
    ctrl.alpha_en = 1;
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    // The brush color carries the alpha only for a solid brush; a gradient's
    // comes from its stops, which the LUT holds but a path does not read, so
    // that case takes the painter opacity alone. (QBrush::color() reports a
    // default, fully opaque color for a gradient brush, so the two agree
    // today -- this says which one is meant.)
    const int colorAlpha = op.gradStops.isEmpty() ? op.fillColor.alpha() : 255;
    ctrl.src_global_alpha = qRound(op.opacity * colorAlpha);

    if (op.gradStops.isEmpty()) {
        // solid brush: single-color gradient (draw_path requires one)
        gradient.count = 1;
        gradient.colors[0] = op.fillColor.rgba();
    } else {
        // Same crop-relative convention as flushGradient.
        BltOp rel = op;
        rel.gradStart -= QPointF(dr.x(), dr.y());
        rel.gradEnd -= QPointF(dr.x(), dr.y());
        makeGradient(rel, &gradient);
    }

    vector.fill_rule = op.fillRule == Qt::WindingFill
                       ? ARTVG_FILL_NON_ZERO : ARTVG_FILL_EVEN_ODD;
    vector.curve_flat_limit = 30;

    dst.buf_type = MPP_PHY_ADDR;
    dst.phy_addr[0] = m_dstPhyAddr;
    dst.fd[0] = m_dstImageFd;
    dst.stride[0] = m_dstStride;
    dst.size = {m_dstSize.width(), m_dstSize.height()};
    dst.format = mpp_format_from_qimage(m_dstFormat);
    dst.crop_en = 1;
    dst.crop = {dr.x(), dr.y(), dr.width(), dr.height()};

    // dst is written by the hardware itself; CPU fallbacks flush their
    // own range via flushCpuWrites(), so no per-op flush is needed here.

    qdisplay_debug("ArtVG path #%d dst=(%d,%d %dx%d) elems=%d rule=%d stops=%u affine=%d",
                 m_cycleId, dr.x(), dr.y(), dr.width(), dr.height(),
                 op.path.elementCount(), (int)vector.fill_rule, gradient.count,
                 matrixPtr != nullptr);

    if (artvg_draw_path(m_vg, &dst, apath, matrixPtr, &ctrl, &gradient, &vector)
        != ARTVG_SUCCESS) {
        artvg_path_free(m_vg, apath);
        qdisplay_debug("path: artvg_draw_path failed, CPU fallback");
        fallbackPaintOp(op, CpuPath::PathFail);
        return;
    }
    artvg_path_free(m_vg, apath);
}

bool ArtVGPaintEngine::getDmaPhy(int fd, unsigned int *phy)
{
    // Shared helper (qdisplay_util.h): kernel-side dma-buf ioctl, the
    // same query the lib's OS layer runs inside artvg_add_dma_fd().
    return qdisplay_dma_buf_phy(fd, phy);
}

// Converts a QPainterPath to an ArtVG path. Qt stores quadratic curves
// as cubic (CurveToElement followed by two CurveToDataElements), so only
// move/line/cubic are emitted.
bool ArtVGPaintEngine::buildArtvgPath(const QPainterPath &p, artvg_path_t *apath)
{
    const int count = p.elementCount();
    if (count < 1)
        return false;

    for (int i = 0; i < count; ++i) {
        const QPainterPath::Element &e = p.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            if (artvg_path_move_to(m_vg, apath, e.x, e.y) != ARTVG_SUCCESS)
                return false;
            break;
        case QPainterPath::LineToElement:
            if (artvg_path_line_to(m_vg, apath, e.x, e.y) != ARTVG_SUCCESS)
                return false;
            break;
        case QPainterPath::CurveToElement: {
            // Control point 1, followed by control point 2 and end point
            if (i + 2 >= count)
                return false;
            const QPainterPath::Element &e1 = p.elementAt(i + 1);
            const QPainterPath::Element &e2 = p.elementAt(i + 2);
            if (e1.type != QPainterPath::CurveToDataElement
                || e2.type != QPainterPath::CurveToDataElement)
                return false;
            if (artvg_path_cubic_to(m_vg, apath, e.x, e.y,
                                    e1.x, e1.y, e2.x, e2.y) != ARTVG_SUCCESS)
                return false;
            i += 2;
            break;
        }
        case QPainterPath::CurveToDataElement:
            break;  // handled with CurveToElement
        }
    }

    return artvg_path_finish(m_vg, apath) == ARTVG_SUCCESS;
}

void ArtVGPaintEngine::makeGradient(const BltOp &op, artvg_gradient_t *g)
{
    g->start.x = qRound(op.gradStart.x());
    g->start.y = qRound(op.gradStart.y());
    g->end.x = qRound(op.gradEnd.x());
    g->end.y = qRound(op.gradEnd.y());
    g->count = qMin<uint32_t>(op.gradStops.size(), VLC_MAX_GRADIENT_STOPS);
    for (uint32_t i = 0; i < g->count; i++) {
        g->colors[i] = op.gradStops[i].second.rgba();
        g->stops[i] = qBound<int>(qRound(op.gradStops[i].first * 255), 0, 255);
    }
    g->precision = ARTVG_GRADIENT_PRECISION_256;
    switch (op.gradSpread) {
    case QGradient::ReflectSpread:
        g->spread = ARTVG_GRADIENT_SPREAD_REFLECT;
        break;
    case QGradient::RepeatSpread:
        g->spread = ARTVG_GRADIENT_SPREAD_REPEAT;
        break;
    default:
        g->spread = ARTVG_GRADIENT_SPREAD_PAD;
        break;
    }
}

void ArtVGPaintEngine::makeMatrix(const QTransform &t, artvg_matrix_t *m,
                                  bool projective)
{
    // QTransform: x' = m11*x + m21*y + dx (dx = m31)
    //             w' = m13*x + m23*y + m33
    // artvg:      x' = m[0][0]*x + m[0][1]*y + m[0][2] (row-major)
    m->m[0][0] = t.m11();
    m->m[0][1] = t.m21();
    m->m[0][2] = t.m31();
    m->m[1][0] = t.m12();
    m->m[1][1] = t.m22();
    m->m[1][2] = t.m32();
    // artvg_affine inverts the full 3x3 before extracting the affine
    // part, so the affine path must keep a pure affine matrix here. Only
    // artvg_projective_allocate consumes the perspective row.
    m->m[2][0] = projective ? t.m13() : 0.0f;
    m->m[2][1] = projective ? t.m23() : 0.0f;
    m->m[2][2] = projective ? t.m33() : 1.0f;
}

QImage *ArtVGPaintEngine::fallbackImage()
{
    if (!m_dstBuf)
        return nullptr;
    if (!m_fallbackImg)
        m_fallbackImg = new QImage(m_dstBuf, m_dstSize.width(),
                                    m_dstSize.height(), m_dstStride,
                                    m_dstFormat);
    return m_fallbackImg;
}

void ArtVGPaintEngine::paintFallback(const char *what,
                                     const std::function<void(QPainter &)> &fn,
                                     bool deviceCoords)
{
    QImage *fb;
    QRegion clip;
    QRect flushRect;
    QPainter fbPainter;

    QDISP_PERF(m_perf.drawFallbackOps++);
    // Submits and waits for everything recorded before this draw, so no
    // hardware command is in flight while the CPU writes below.
    flushPending();

    fb = fallbackImage();
    clip = effectiveClip();
    if (!fb)
        return;

    // Nothing of this draw lies inside the region being repainted: Qt
    // hands the widget's draws over whether or not they fall in it, and
    // the clip is what says so. Painting anyway would composite the
    // whole drawing again over pixels that are not being repainted --
    // for a semi-transparent glyph that means its edges grow bolder
    // with every partial repaint.
    if (clip.isEmpty())
        return;

    int64_t rasterNs = 0;
    QDispPerf rasterTimer(&rasterNs);
    fbPainter.begin(fb);
    fbPainter.setCompositionMode(state->compositionMode());
    fbPainter.setOpacity(state->opacity());
    fbPainter.setPen(state->pen());
    fbPainter.setBrush(state->brush());
    fbPainter.setFont(state->font());
    fbPainter.setRenderHints(state->renderHints());

    // systemClip (set by drawWidget) is in device coordinates and must be
    // applied before the transform to avoid coordinate doubling. QPainter
    // freezes a clip in device coordinates when it is set (the region is
    // mapped through the matrix in effect at set time), so set it while
    // the painter is untransformed and it will constrain the transformed
    // primitives below correctly.
    if (!clip.isEmpty()) {
        flushRect = clip.boundingRect();
        qdisplay_debug("paintFallback clip=%d rects=(%d,%d %dx%d) dev=%d",
                     clip.rectCount(),
                     flushRect.x(), flushRect.y(),
                     flushRect.width(), flushRect.height(), deviceCoords);
        fbPainter.setClipRegion(clip);
    }

    // drawImage/drawPixmap/drawRects already receive paint-device
    // coordinates; text/path/line/ellipse receive logical coordinates
    // that need the widget-to-device transform.
    if (!deviceCoords)
        fbPainter.setTransform(state->transform());

    fn(fbPainter);
    fbPainter.end();
    rasterTimer.stop();

    // Push these CPU writes to memory right away: a later hardware op in
    // this frame must see them, and syncing only after it has touched the
    // same cache lines would undo its output instead.
    if (flushRect.isEmpty())
        flushRect = QRect(0, 0, m_dstSize.width(), m_dstSize.height());
    flushRect.adjust(-1, -1, 1, 1);
    // On the books first: the sync below clears what it covers.
    m_cpuWrote += flushRect;
    int64_t flushNs = 0;
    flushCpuWritesTimed(flushRect, &flushNs);

    QDISP_PERF(m_perf.drawFallbackNs += rasterNs + flushNs);
    QDISP_PERF(traceFallback(what, flushRect, rasterNs, flushNs));
#ifndef QDISP_PERF_ENABLE
    Q_UNUSED(what);
#endif
}
