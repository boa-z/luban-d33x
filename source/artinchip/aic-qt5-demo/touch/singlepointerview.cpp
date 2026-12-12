/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "singlepointerview.h"

#include "theme.h"

#include <QDebug>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QTimer>
#include <QTouchEvent>

#include <cmath>

namespace {
const int kMouseId = 1000;
const qreal kHudRefreshMs = 100.0;

const qreal kTrailWidth = 5.0;
/* Path length over which the trail walks the full hue sweep and back, so
 * a short stroke still shows colour and a long one does not strobe. */
const qreal kTrailHueSpan = 1400.0;
const qreal kMarkerMinRadius = 21.0;
const qreal kMarkerPressureScale = 11.0;
const qreal kMarkerHalo = 7.0;
const qreal kMarkerCore = 3.4;
const qreal kMarkerRingWidth = 5.0;

/* Same contact mark the rail icon draws, walked along a cyan-to-indigo
 * ramp by how far the finger has travelled. */
QColor trailColor(qreal travel)
{
    qreal phase = std::fmod(travel / kTrailHueSpan, 2.0);
    if (phase > 1.0)
        phase = 2.0 - phase;

    QColor color;
    color.setHsv(int(186.0 + phase * 74.0), 195, 232);
    return color;
}
} // namespace

SinglePointerView::SinglePointerView(QWidget *parent)
    : TestView(parent)
{
    m_clock.start();

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(16);   // cap repaints at ~60 fps
    connect(m_refreshTimer, &QTimer::timeout,
            this, [this]() { flushPendingUpdate(); });
    // Started only while a finger is down; idle pages stay quiet.
}

void SinglePointerView::ensureScene()
{
    if (size().isEmpty())
        return;
    if (m_scene.isNull() || m_scene.size() != size())
        resetScene();
}

void SinglePointerView::resetScene()
{
    if (size().isEmpty())
        return;

    // One scene per page (background + trail); reset is a discrete user
    // action, so redrawing the static background here is not per-frame.
    m_scene = QPixmap(size());
    if (!m_scene.isNull()) {
        QPainter painter(&m_scene);
        Theme::paint_background(painter, rect());
    }
}

void SinglePointerView::drawSceneSegment(const QPointF &to)
{
    if (m_scene.isNull())
        ensureScene();
    if (m_scene.isNull())
        return;

    QPainter painter(&m_scene);
    painter.setRenderHint(QPainter::Antialiasing, true);
    m_travel += QLineF(m_lastDrawnPoint, to).length();
    painter.setPen(QPen(trailColor(m_travel), kTrailWidth, Qt::SolidLine,
                        Qt::RoundCap, Qt::RoundJoin));
    painter.drawLine(m_lastDrawnPoint, to);
    m_lastDrawnPoint = to;
}

void SinglePointerView::queueDirty(const QRectF &rect)
{
    if (m_updatePending)
        m_pendingRect = m_pendingRect.united(rect);
    else
        m_pendingRect = rect;
    m_updatePending = true;
}

QRectF SinglePointerView::pointVisualRect(const QPointF &pos) const
{
    // Covers the halo: the ring at full pressure plus its glow.
    const qreal reach = kMarkerMinRadius + kMarkerPressureScale
                        + kMarkerHalo + 2.0;
    return QRectF(pos.x() - reach, pos.y() - reach, reach * 2.0, reach * 2.0);
}

QRectF SinglePointerView::hudRect() const
{
    // Generous box: HUD text length grows with coordinates and speed.
    return QRectF(0.0, 0.0, 380.0, 250.0);
}

void SinglePointerView::flushPendingUpdate()
{
    if (m_updatePending) {
        QRectF damage = m_pendingRect;
        m_pendingRect = QRectF();
        m_updatePending = false;

        // The marker is drawn at this snapshot, so its rect must be part
        // of the same update; samples after this only affect the next
        // frame and cannot move the marker outside this frame's clip.
        damage |= pointVisualRect(m_pendingPoint);
        m_framePoint = m_pendingPoint;
        m_hasFramePoint = true;

        const qint64 now = m_clock.elapsed();
        if (now - m_lastHudMs >= qint64(kHudRefreshMs)) {
            damage |= hudRect();
            m_lastHudMs = now;
        }
        update(damage.toAlignedRect().adjusted(-2, -2, 2, 2));
    } else if (m_active) {
        // Live hold time needs ~10 Hz even when the finger is still.
        const qint64 now = m_clock.elapsed();
        if (now - m_lastHudMs >= qint64(kHudRefreshMs)) {
            m_lastHudMs = now;
            update(hudRect().toAlignedRect());
        }
    } else {
        m_refreshTimer->stop();
    }
}

void SinglePointerView::reset()
{
    m_current = QPointF();
    m_activeId = -1;
    m_lastId = -1;
    m_active = false;
    m_finished = false;
    m_cancelled = false;
    m_hasFramePoint = false;
    m_pressure = 0.0;
    m_moves = 0;
    m_maxSpeed = 0.0;
    m_pressMs = 0;
    m_durationMs = 0;
    m_lastMovePos = QPointF();
    m_lastMoveMs = 0;
    m_lastDrawnPoint = QPointF();
    m_travel = 0.0;
    m_framePoint = QPointF();
    m_pendingPoint = QPointF();
    m_extraIds.clear();
    m_pendingRect = QRectF();
    m_updatePending = false;
    m_lastHudMs = m_clock.elapsed();
    m_refreshTimer->stop();
    resetScene();
    update();
}

void SinglePointerView::clearActive()
{
    m_active = false;
    m_activeId = -1;
    m_updatePending = false;
    m_pendingRect = QRectF();
    m_refreshTimer->stop();
}

void SinglePointerView::beginTracking(int id, const QPointF &pos,
                                      qreal pressure)
{
    m_active = true;
    m_activeId = id;
    m_lastId = id;
    m_current = pos;
    m_pressure = pressure;
    m_moves = 0;
    m_maxSpeed = 0.0;
    m_pressMs = m_clock.elapsed();
    m_durationMs = 0;
    m_lastMovePos = pos;
    m_lastMoveMs = m_pressMs;
    m_lastDrawnPoint = pos;
    m_framePoint = pos;
    m_pendingPoint = pos;
    m_hasFramePoint = true;
    m_finished = false;
    m_cancelled = false;
    m_extraIds.clear();
    m_pendingRect = QRectF();
    m_updatePending = false;
    m_lastHudMs = m_pressMs;

    // Keep earlier strokes; the header Reset button clears the scene.
    // Put a dot at the press point so a tap is visible before any move.
    ensureScene();
    if (!m_scene.isNull()) {
        QPainter painter(&m_scene);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::cyan());
        painter.drawEllipse(pos, 2.5, 2.5);
    }

    m_refreshTimer->start();
    update();
}

void SinglePointerView::updateTracking(const QPointF &pos, qreal pressure)
{
    if (!m_active)
        return;

    const qint64 now = m_clock.elapsed();
    const qint64 dt = now - m_lastMoveMs;
    const qreal distance = QLineF(m_lastMovePos, pos).length();
    if (dt > 0) {
        const qreal speed = distance * 1000.0 / qreal(dt);
        m_maxSpeed = qMax(m_maxSpeed, speed);
    }
    ++m_moves;

    // Rasterize only the new segment into the scene.  Painting never
    // walks the trail again, so frame cost is independent of its length.
    const QPointF from = m_lastDrawnPoint;
    drawSceneSegment(pos);

    queueDirty(pointVisualRect(m_framePoint));
    queueDirty(pointVisualRect(pos));
    queueDirty(QRectF(from, pos).normalized().adjusted(-8.0, -8.0,
                                                      8.0, 8.0));

    m_current = pos;
    m_pressure = pressure;
    m_lastMovePos = pos;
    m_lastMoveMs = now;
    m_pendingPoint = pos;
}

void SinglePointerView::endTracking(const QPointF &pos, bool cancelled)
{
    if (!m_active)
        return;

    // Include the release position in the scene.
    if (!m_scene.isNull()
            && QLineF(m_lastDrawnPoint, pos).length() > 0.5) {
        drawSceneSegment(pos);
    }

    m_current = pos;
    m_durationMs = m_clock.elapsed() - m_pressMs;
    m_active = false;
    m_activeId = -1;
    m_finished = true;
    m_cancelled = cancelled;
    m_framePoint = pos;
    m_pendingPoint = pos;
    // The marker goes away with the finger, the way the multi-finger
    // surface behaves; the trail is what stays on the page.
    m_hasFramePoint = false;

    // State and bottom hint changed: one full repaint is fine here.
    m_pendingRect = QRectF();
    m_updatePending = false;
    m_lastHudMs = m_clock.elapsed();
    m_refreshTimer->stop();
    update();
}

void SinglePointerView::handleTouch(QTouchEvent *event)
{
    const QList<QTouchEvent::TouchPoint> points = event->touchPoints();

    if (event->type() == QEvent::TouchCancel) {
        if (m_active)
            endTracking(m_current, true);
        return;
    }

    if (event->type() == QEvent::TouchBegin) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.state() != Qt::TouchPointPressed)
                continue;
            if (!m_active) {
                beginTracking(point.id(), point.pos(), point.pressure());
            } else if (point.id() != m_activeId) {
                const int before = m_extraIds.size();
                m_extraIds.insert(point.id());
                if (m_extraIds.size() != before) {
                    m_pendingRect = QRectF();
                    m_updatePending = false;
                    m_framePoint = m_current;
                    m_hasFramePoint = true;
                    m_lastHudMs = m_clock.elapsed();
                    update();
                }
            }
        }
        return;
    }

    if (event->type() == QEvent::TouchUpdate) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (!m_active)
                break;
            if (point.id() == m_activeId) {
                if (point.state() == Qt::TouchPointMoved)
                    updateTracking(point.pos(), point.pressure());
            } else if (point.state() != Qt::TouchPointReleased) {
                const int before = m_extraIds.size();
                m_extraIds.insert(point.id());
                if (m_extraIds.size() != before) {
                    m_pendingRect = QRectF();
                    m_updatePending = false;
                    m_framePoint = m_current;
                    m_hasFramePoint = true;
                    m_lastHudMs = m_clock.elapsed();
                    update();
                }
            }
        }
        return;
    }

    if (event->type() == QEvent::TouchEnd) {
        for (const QTouchEvent::TouchPoint &point : points) {
            if (m_active && point.id() == m_activeId
                    && point.state() == Qt::TouchPointReleased) {
                endTracking(point.pos(), false);
            }
        }
        // TouchEnd means the sequence is over; never keep a stale id.
        if (m_active)
            endTracking(m_current, false);
    }
}

void SinglePointerView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        beginTracking(kMouseId, event->pos(), 1.0);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SinglePointerView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_active && (event->buttons() & Qt::LeftButton)) {
        updateTracking(event->pos(), 1.0);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void SinglePointerView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_active && event->button() == Qt::LeftButton) {
        endTracking(event->pos(), false);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void SinglePointerView::paintContent(QPainter &painter)
{
    const bool hasPoint = m_lastId >= 0;
    const qreal durationMs =
            m_active ? qreal(m_clock.elapsed() - m_pressMs) : qreal(m_durationMs);
    const QRectF clip = QRectF(paintRegion());

    // One opaque scene blit per frame: background + all committed trail
    // segments were rasterized when they arrived.  CompositionMode_Source
    // is a plain copy (no per-pixel alpha blending) even on the CPU
    // fallback path used by the GE2D engine for non-DMA-BUF pixmaps.
    ensureScene();
    if (m_scene.isNull()) {
        painter.fillRect(paintRegion(), QColor(11, 13, 18));
    } else {
        const QRect dirty = paintRegion();
        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        if (!dirty.isEmpty() && m_scene.rect().contains(dirty))
            painter.drawPixmap(dirty, m_scene, dirty);
        else
            painter.drawPixmap(0, 0, m_scene);
        painter.restore();
    }

    if (hasPoint) {
        if (m_hasFramePoint
                && pointVisualRect(m_framePoint).intersects(clip)) {
            const QPointF pos = m_framePoint;
            const qreal pressure = Theme::clamp(m_pressure, 0.0, 1.0);
            const qreal radius = kMarkerMinRadius
                                 + pressure * kMarkerPressureScale;
            const QColor ink = trailColor(m_travel);

            // Halo first, then ring and core on top of it: the contact
            // mark the finger surfaces themselves draw, with the ring
            // walking the same colour ramp as the trail behind it.
            QColor halo = ink;
            halo.setAlpha(38);
            painter.setPen(Qt::NoPen);
            painter.setBrush(halo);
            painter.drawEllipse(pos, radius + kMarkerHalo,
                                radius + kMarkerHalo);

            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(ink, kMarkerRingWidth));
            painter.drawEllipse(pos, radius, radius);

            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(255, 255, 255));
            painter.drawEllipse(pos, kMarkerCore, kMarkerCore);
        }
    }

    if (hudRect().intersects(clip)) {
        QStringList hud;
        hud << QStringLiteral("单指轨迹测试");
        hud << QStringLiteral("状态：%1")
               .arg(!hasPoint ? QStringLiteral("等待")
                              : (m_active ? QStringLiteral("按下")
                                          : (m_cancelled
                                             ? QStringLiteral("已取消")
                                             : QStringLiteral("已抬起"))));
        if (hasPoint) {
            hud << QStringLiteral("触点 ID：%1").arg(m_lastId);
            hud << QStringLiteral("坐标：x=%1  y=%2")
                   .arg(qRound(m_current.x()))
                   .arg(qRound(m_current.y()));
            hud << (m_pressure > 0.0
                    ? QStringLiteral("压力：%1").arg(m_pressure, 0, 'f', 2)
                    : QStringLiteral("压力：未上报"));
            hud << QStringLiteral("移动次数：%1").arg(m_moves);
            hud << QStringLiteral("按住时长：%1 s")
                   .arg(durationMs / 1000.0, 0, 'f', 2);
            hud << QStringLiteral("最大速度：%1 px/s")
                   .arg(m_maxSpeed, 0, 'f', 0);
            hud << QStringLiteral("多余触点：%1").arg(m_extraIds.size());
        }
        drawHud(painter, hud);
    }

    if (QRectF(0.0, height() - 90.0, width(), 90.0).intersects(clip)) {
        if (m_extraIds.size() > 0) {
            drawBottomHint(painter,
                           QStringLiteral("检测到 %1 个多余触点："
                                          "只跟踪第一个手指")
                           .arg(m_extraIds.size()),
                           Theme::amber());
        } else if (m_active) {
            drawBottomHint(painter,
                           QStringLiteral("用一根手指拖动，观察轨迹与速度"),
                           Theme::amber());
        } else if (m_finished) {
            drawBottomHint(painter,
                           QStringLiteral("已抬起 ｜ 轨迹保留，点「清屏」"
                                          "重新开始"),
                           Theme::amber());
        } else {
            drawBottomHint(painter,
                           QStringLiteral("用一根手指拖动或绘制，验证连续上报"),
                           Theme::amber());
        }
    }
}
