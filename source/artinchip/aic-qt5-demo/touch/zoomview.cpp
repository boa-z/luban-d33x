/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "zoomview.h"

#include "theme.h"

#include <QLineF>

#include <QtMath>
#include <QLinearGradient>
#include <QPainterPath>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QTouchEvent>
#include <QWheelEvent>

namespace {
const qreal kMinScale = 0.4;
const qreal kMaxScale = 5.0;
const qreal kHudRefreshMs = 100.0;

/* The card is baked at this multiple of its on-screen size.  1 leaves the
 * default view pixel-exact but gives the zoom nothing to magnify: at 5x the
 * 326 px card is stretched across 1630.  2 moves that exactness to 2x, where
 * a pinch usually ends up, and pays for it with one hardware minification
 * when the card is shown at 1x.  Every measurement in the artwork is a
 * percentage of the bake, so the picture itself does not change. */
constexpr int kCardOversample = 2;
}

ZoomView::ZoomView(QWidget *parent)
    : TestView(parent)
{
    m_clock.start();

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(16);   // ~60 fps, merged
    connect(m_refreshTimer, &QTimer::timeout,
            this, [this]() { flushPending(); });
}

void ZoomView::ensureCard()
{
    if (width() <= 0 || height() <= 0)
        return;

    const int side = qMax(80, qRound(qMin(width(), height()) * 0.66));
    if (!m_card.isNull() && m_cardSide == side)
        return;

    m_cardSide = side;
    m_card = QPixmap();

    const int bake = side * kCardOversample;

    // Baked once per size.  Everything drawn here is a one-off CPU pass;
    // what the pinch itself costs is the copy below, which the engine
    // makes on the hardware -- the card is blitted at 1:1 and handed to
    // artvg_affine once the gesture scales it.
    //
    // Baked into an image and passed through QPixmap::fromImage() rather
    // than painted straight into a pixmap: the platform's pixmaps are
    // premultiplied, and the engine rasterizes premultiplied sources on
    // the CPU, so a card painted the direct way would be redrawn by the
    // CPU on every pinch frame.
    //
    // Opaque, corners included: the card reaches the screen as a block
    // copy, and that copy carries no alpha -- transparent corners would
    // arrive as black ones.  The corners take the bench's own dark, which
    // keeps the rounded look without depending on the alpha.
    QImage card(bake, bake, QImage::Format_RGB32);
    card.fill(QColor(17, 22, 31));

    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal unit = bake / 100.0;   // every measurement, in card percent
    const QRectF frame(0.0, 0.0, bake, bake);
    const qreal radius = bake * 0.05;
    QPainterPath rounded;
    rounded.addRoundedRect(frame.adjusted(1.0, 1.0, -1.0, -1.0),
                           radius, radius);

    painter.save();
    painter.setClipPath(rounded);

    // A dark face with a little depth, then the bench's own grid so the
    // card reads as part of the bench rather than pasted onto it.
    QLinearGradient face(frame.topLeft(), frame.bottomLeft());
    face.setColorAt(0.0, QColor(31, 39, 54));
    face.setColorAt(1.0, QColor(14, 18, 26));
    painter.fillRect(frame, face);

    painter.setPen(QPen(QColor(255, 255, 255, 10), qMax(1.0, unit * 0.6)));
    for (int i = 1; i < 8; ++i) {
        const qreal at = bake * i / 8.0;
        painter.drawLine(QPointF(at, 0.0), QPointF(at, bake));
        painter.drawLine(QPointF(0.0, at), QPointF(bake, at));
    }

    // Crosshair: the pan reference (the HUD reports the same numbers).
    painter.setPen(QPen(QColor(255, 255, 255, 34), qMax(1.0, unit * 0.5)));
    painter.drawLine(QPointF(0.0, bake / 2.0), QPointF(bake, bake / 2.0));
    painter.drawLine(QPointF(bake / 2.0, 0.0), QPointF(bake / 2.0, bake));

    // Rings, and a tick per 15 degrees between the outer two: a target
    // whose lines make the zoom legible at any scale.
    painter.setBrush(Qt::NoBrush);
    const qreal ringWidth = qMax(1.0, unit * 0.7);
    painter.setPen(QPen(QColor(255, 255, 255, 46), ringWidth));
    painter.drawEllipse(QPointF(bake / 2.0, bake / 2.0), bake * 0.15,
                        bake * 0.15);
    painter.drawEllipse(QPointF(bake / 2.0, bake / 2.0), bake * 0.30,
                        bake * 0.30);
    painter.setPen(QPen(QColor(129, 140, 248, 210), ringWidth * 1.6));
    painter.drawEllipse(QPointF(bake / 2.0, bake / 2.0), bake * 0.42,
                        bake * 0.42);

    painter.setPen(QPen(QColor(255, 255, 255, 80), ringWidth));
    for (int i = 0; i < 24; ++i) {
        const qreal angle = i * M_PI / 12.0;
        const QPointF dir(qCos(angle), qSin(angle));
        const QPointF centre(bake / 2.0, bake / 2.0);
        const qreal inner = bake * (i % 6 == 0 ? 0.30 : 0.345);
        const qreal outer = bake * 0.40;
        painter.drawLine(centre + dir * inner, centre + dir * outer);
    }

    // Centre mark, in the second accent: the point the pan is measured
    // from.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(34, 211, 238));
    painter.drawEllipse(QPointF(bake / 2.0, bake / 2.0), unit * 1.5,
                        unit * 1.5);

    // In the corner rather than under the rings: the ticks reach 0.40 of
    // the card from its centre, and a centred label sat in their way.
    painter.setFont(Theme::font(qRound(unit * 4.2), true));
    painter.setPen(QColor(200, 212, 232, 190));
    painter.drawText(QRectF(bake * 0.07, bake * 0.84,
                            bake * 0.86, bake * 0.10),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("AIC TOUCH"));

    painter.restore();

    // A soft edge, so the card reads as a print rather than a rectangle
    // pasted onto the bench.  Deliberately not a theme colour: the bake is
    // cached by size, and the engine caches pixmaps by size and format, so
    // a themed card would keep the colours of the theme it was made for.
    // Opaque for the same reason the card is: this stroke sits on the
    // block copy, which carries no alpha.
    QPen edge(QColor(104, 116, 138));
    edge.setWidthF(qMax(2.0, unit * 0.6));
    painter.setPen(edge);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(rounded);
    painter.end();

    m_card = QPixmap::fromImage(card);
    if (m_card.isNull())
        m_cardSide = 0;

    m_lastCardRect = QRectF();
}

void ZoomView::snapshotFrame()
{
    m_frameScale = m_scale;
    m_framePan = m_pan;
    m_framePoints = m_points;
    m_frameDistance = m_lastDistance;
    m_frameValid = true;
}

QRectF ZoomView::cardRect(qreal scale, const QPointF &pan) const
{
    if (m_cardSide <= 0)
        return QRectF();
    const qreal half = m_cardSide * scale / 2.0;
    const QPointF c = QRectF(rect()).center() + pan;
    return QRectF(c.x() - half, c.y() - half, half * 2.0, half * 2.0);
}

QRectF ZoomView::pointVisualRect(const QPointF &pos) const
{
    return QRectF(pos.x() - 20.0, pos.y() - 20.0, 40.0, 40.0);
}

QRectF ZoomView::hudRect() const
{
    return QRectF(0.0, 0.0, 380.0, 250.0);
}

QRectF ZoomView::hintRect() const
{
    return QRectF(0.0, height() - 90.0, width(), 90.0);
}

int ZoomView::hintState() const
{
    if (m_cancelCount > 0)
        return 4;
    if (!m_framePoints.isEmpty() && m_frameScale <= kMinScale + 0.001)
        return 2;
    if (!m_framePoints.isEmpty() && m_frameScale >= kMaxScale - 0.001)
        return 3;
    if (m_framePoints.size() >= 2)
        return 1;
    return 0;
}

void ZoomView::requestRepaint()
{
    m_updatePending = true;
    if (!m_refreshTimer->isActive())
        m_refreshTimer->start();
}

void ZoomView::flushPending()
{
    if (!m_updatePending) {
        m_refreshTimer->stop();
        return;
    }
    m_updatePending = false;

    ensureCard();
    snapshotFrame();

    const QRectF newCard = cardRect(m_frameScale, m_framePan);
    QRectF damage = m_lastCardRect.isNull()
            ? newCard : m_lastCardRect.united(newCard);

    // Erase old touch squares and reserve the new ones.
    for (QHash<int, QPointF>::const_iterator it = m_lastFramePoints.constBegin();
         it != m_lastFramePoints.constEnd(); ++it) {
        damage |= pointVisualRect(it.value());
    }
    for (QHash<int, QPointF>::const_iterator it = m_framePoints.constBegin();
         it != m_framePoints.constEnd(); ++it) {
        damage |= pointVisualRect(it.value());
    }

    const qint64 now = m_clock.elapsed();
    if (damage.intersects(hudRect())
            || now - m_lastHudMs >= qint64(kHudRefreshMs)) {
        damage |= hudRect();
        m_lastHudMs = now;
    }

    const int state = hintState();
    if (state != m_lastHintState || damage.intersects(hintRect())) {
        damage |= hintRect();
        m_lastHintState = state;
    }

    m_lastCardRect = newCard;
    m_lastFramePoints = m_framePoints;

    if (!damage.isEmpty())
        update(damage.toAlignedRect().adjusted(-2, -2, 2, 2));
}

void ZoomView::fullUpdate()
{
    ensureCard();
    snapshotFrame();
    m_updatePending = false;
    m_refreshTimer->stop();
    m_lastCardRect = cardRect(m_frameScale, m_framePan);
    m_lastFramePoints = m_framePoints;
    m_lastHintState = hintState();
    m_lastHudMs = m_clock.elapsed();
    update();
}

void ZoomView::reset()
{
    m_points.clear();
    m_order.clear();
    m_pairA = -1;
    m_pairB = -1;
    m_pairActive = false;
    m_prevDistance = 0.0;
    m_prevMid = QPointF();
    m_lastDistance = 0.0;
    m_scale = 1.0;
    m_pan = QPointF();
    m_maxFingers = 0;
    m_cancelCount = 0;
    m_mouseDragging = false;

    m_frameValid = true;
    m_frameScale = 1.0;
    m_framePan = QPointF();
    m_framePoints.clear();
    m_frameDistance = 0.0;
    m_lastCardRect = QRectF();
    m_lastFramePoints.clear();
    m_lastHintState = -1;
    m_lastHudMs = 0;
    m_updatePending = false;
    m_refreshTimer->stop();
    update();
}

void ZoomView::clearActive()
{
    m_points.clear();
    m_order.clear();
    m_pairActive = false;
    m_pairA = -1;
    m_pairB = -1;
    m_prevDistance = 0.0;

    m_frameValid = true;
    m_frameScale = m_scale;
    m_framePan = m_pan;
    m_framePoints.clear();
    m_frameDistance = m_lastDistance;
    m_lastFramePoints.clear();
    m_lastCardRect = cardRect(m_frameScale, m_framePan);
    m_lastHintState = -1;
    m_lastHudMs = 0;
    m_updatePending = false;
    m_refreshTimer->stop();
}

void ZoomView::zoomAround(const QPointF &anchor, qreal newScale)
{
    newScale = Theme::clamp(newScale, kMinScale, kMaxScale);
    if (qFuzzyCompare(newScale, m_scale))
        return;

    const QPointF c = QRectF(rect()).center();
    const qreal ratio = newScale / m_scale;
    // screen = c + pan + scale * content; keep the content point under
    // |anchor| fixed while the scale changes.
    m_pan = anchor - c - ratio * (anchor - c - m_pan);
    m_scale = newScale;
}

void ZoomView::syncPair(bool rebase)
{
    if (m_order.size() < 2) {
        m_pairActive = false;
        m_pairA = -1;
        m_pairB = -1;
        m_prevDistance = 0.0;
        return;
    }

    const int a = m_order.at(0);
    const int b = m_order.at(1);
    const QPointF pa = m_points.value(a);
    const QPointF pb = m_points.value(b);
    const qreal distance = QLineF(pa, pb).length();
    const QPointF mid = (pa + pb) / 2.0;

    if (rebase || !m_pairActive || a != m_pairA || b != m_pairB) {
        m_pairA = a;
        m_pairB = b;
        m_pairActive = true;
        m_prevDistance = distance;
        m_prevMid = mid;
    } else {
        if (m_prevDistance > 1.0 && distance > 1.0) {
            m_pan += mid - m_prevMid;                 // two-finger pan
            zoomAround(mid, m_scale * (distance / m_prevDistance));
        }
        m_prevDistance = distance;
        m_prevMid = mid;
    }

    m_lastDistance = distance;
}

void ZoomView::handleTouch(QTouchEvent *event)
{
    if (event->type() == QEvent::TouchCancel) {
        ++m_cancelCount;
        m_points.clear();
        m_order.clear();
        m_pairActive = false;
        m_pairA = -1;
        m_pairB = -1;
        m_prevDistance = 0.0;
        fullUpdate();
        return;
    }

    const QList<QTouchEvent::TouchPoint> points = event->touchPoints();
    bool structureChanged = false;

    if (event->type() == QEvent::TouchBegin) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.state() != Qt::TouchPointPressed)
                continue;
            if (!m_points.contains(point.id())) {
                m_points.insert(point.id(), point.pos());
                m_order.append(point.id());
                structureChanged = true;
            }
        }
        syncPair(true);
    } else if (event->type() == QEvent::TouchUpdate) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.state() == Qt::TouchPointPressed
                    && !m_points.contains(point.id())) {
                m_points.insert(point.id(), point.pos());
                m_order.append(point.id());
                structureChanged = true;
            } else if (point.state() == Qt::TouchPointReleased) {
                if (m_points.contains(point.id())) {
                    m_points.remove(point.id());
                    m_order.removeAll(point.id());
                    structureChanged = true;
                }
            } else if (m_points.contains(point.id())) {
                m_points.insert(point.id(), point.pos());
            }
        }
        syncPair(structureChanged);
    } else if (event->type() == QEvent::TouchEnd) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.state() == Qt::TouchPointReleased
                    && m_points.contains(point.id())) {
                m_points.remove(point.id());
                m_order.removeAll(point.id());
            }
        }
        // TouchEnd closes the sequence; drop stale ids defensively.
        m_points.clear();
        m_order.clear();
        structureChanged = true;
        syncPair(true);
    }

    m_maxFingers = qMax(m_maxFingers, m_points.size());

    // Press/lift are discrete: paint immediately (and clear the center
    // hint on the first touch).  Moves are merged at ~60 fps.
    if (structureChanged || event->type() == QEvent::TouchBegin
            || event->type() == QEvent::TouchEnd) {
        fullUpdate();
    } else {
        requestRepaint();
    }
}

void ZoomView::wheelEvent(QWheelEvent *event)
{
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        QWidget::wheelEvent(event);
        return;
    }
    const qreal factor = delta > 0 ? 1.12 : 1.0 / 1.12;
    zoomAround(event->pos(), m_scale * factor);
    requestRepaint();
    event->accept();
}

void ZoomView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_mouseDragging = true;
        m_mouseLast = event->pos();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ZoomView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_mouseDragging && (event->buttons() & Qt::LeftButton)) {
        m_pan += event->pos() - m_mouseLast;
        m_mouseLast = event->pos();
        requestRepaint();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void ZoomView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_mouseDragging = false;
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ZoomView::paintContent(QPainter &painter)
{
    Theme::paint_background(painter, rect());

    ensureCard();
    if (!m_frameValid)
        snapshotFrame();

    const QRectF clip = QRectF(paintRegion());
    const QPointF center = QRectF(rect()).center();

    // One opaque card blit at the frame snapshot's scale/pan.  The card
    // is pre-rendered, so no checkerboard cells, circles or card text
    // are drawn per frame.
    if (m_cardSide > 0) {
        const QRectF cr = cardRect(m_frameScale, m_framePan);
        if (cr.intersects(clip)) {
            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.translate(center + m_framePan);
            painter.scale(m_frameScale, m_frameScale);
            // Into the card's design box: the pixmap is baked kCardOversample
            // times larger, so the hardware minifies it at 1x and has the
            // detail to magnify once the gesture zooms in.
            painter.drawPixmap(QRectF(-m_cardSide / 2.0, -m_cardSide / 2.0,
                                      m_cardSide, m_cardSide),
                               m_card, QRectF(m_card.rect()));
            painter.restore();
        }
    }

    // Touch points are solid squares: GE2D hardware fills, and no
    // per-finger text layout on the 60 Hz path.
    for (QHash<int, QPointF>::const_iterator it = m_framePoints.constBegin();
         it != m_framePoints.constEnd(); ++it) {
        const QPointF pos = it.value();
        if (!pointVisualRect(pos).intersects(clip))
            continue;
        painter.fillRect(QRectF(pos.x() - 6.0, pos.y() - 6.0, 12.0, 12.0),
                         Theme::cyan());
    }

    if (hudRect().intersects(clip)) {
        QStringList hud;
        hud << QStringLiteral("双指缩放测试")
            << QStringLiteral("缩放：%1 x").arg(m_frameScale, 0, 'f', 2)
            << QStringLiteral("指距：%1 px")
               .arg(m_frameDistance, 0, 'f', 0)
            << QStringLiteral("触点数：%1 / 最多 %2")
               .arg(m_framePoints.size()).arg(m_maxFingers)
            << QStringLiteral("平移：x=%1  y=%2")
               .arg(qRound(m_framePan.x())).arg(qRound(m_framePan.y()))
            << QStringLiteral("缩放范围：%1 x ~ %2 x")
               .arg(kMinScale, 0, 'f', 1).arg(kMaxScale, 0, 'f', 1);
        drawHud(painter, hud);
    }

    if (hintRect().intersects(clip)) {
        const int state = hintState();
        if (state == 4) {
            drawBottomHint(painter,
                           QStringLiteral("检测到 %1 次 TouchCancel："
                                          "请检查触摸驱动或权限")
                           .arg(m_cancelCount),
                           Theme::red());
        } else if (state == 2) {
            drawBottomHint(painter, QStringLiteral("已达最小 0.4x"),
                           Theme::amber());
        } else if (state == 3) {
            drawBottomHint(painter, QStringLiteral("已达最大 5.0x"),
                           Theme::amber());
        } else if (state == 1) {
            drawBottomHint(painter, QStringLiteral("双指缩放 / 平移中…"),
                           Theme::green());
        } else {
            drawBottomHint(painter,
                           QStringLiteral("双指开合缩放 ｜ 双指拖动"
                                          "平移 ｜ 滚轮也可缩放"));
        }
    }

    // Keep the frame bookkeeping consistent for full/expose paints too.
    m_lastCardRect = cardRect(m_frameScale, m_framePan);
    m_lastFramePoints = m_framePoints;
    if (hudRect().intersects(clip))
        m_lastHudMs = m_clock.elapsed();
    if (hintRect().intersects(clip))
        m_lastHintState = hintState();
}
