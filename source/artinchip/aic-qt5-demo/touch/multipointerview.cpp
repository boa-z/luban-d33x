/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "multipointerview.h"

#include "theme.h"

#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QTimer>
#include <QTouchEvent>

namespace {
const qreal kHudRefreshMs = 100.0;
}

MultiPointerView::MultiPointerView(QWidget *parent)
    : TestView(parent)
{
    m_clock.start();

    m_refreshTimer = new QTimer(this);
    // Ten finger circles + ID text are CPU fallbacks on GE2D; 30 fps
    // is the point where tracking still feels smooth without letting a
    // ten-finger session saturate the CPU.
    m_refreshTimer->setInterval(33);
    connect(m_refreshTimer, &QTimer::timeout, this, [this]() {
        if (m_updatePending)
            snapshotAndUpdate(false);
        else
            m_refreshTimer->stop();
    });
}

void MultiPointerView::ensureScene()
{
    if (size().isEmpty())
        return;
    if (m_scene.isNull() || m_scene.size() != size())
        resetScene();
}

void MultiPointerView::resetScene()
{
    if (size().isEmpty())
        return;

    m_scene = QPixmap(size());
    if (!m_scene.isNull()) {
        QPainter painter(&m_scene);
        Theme::paint_background(painter, rect());
    }
}

void MultiPointerView::reset()
{
    m_tracks.clear();
    m_lastDrawn.clear();
    m_frameTracks.clear();
    m_colors.clear();
    m_seenIds.clear();
    m_pendingRect = QRectF();
    m_updatePending = false;
    m_lastHudMs = m_clock.elapsed();
    m_maxActive = 0;
    m_pressCount = 0;
    m_releaseCount = 0;
    m_cancelCount = 0;
    m_duplicatePresses = 0;
    m_refreshTimer->stop();
    resetScene();
    update();
}

void MultiPointerView::clearActive()
{
    m_tracks.clear();
    m_lastDrawn.clear();
    m_frameTracks.clear();
    m_pendingRect = QRectF();
    m_updatePending = false;
    m_refreshTimer->stop();
}

QColor MultiPointerView::colorFor(int id)
{
    QHash<int, QColor>::const_iterator it = m_colors.constFind(id);
    if (it != m_colors.constEnd())
        return it.value();

    static const QColor palette[] = {
        QColor(74, 163, 255),   // blue
        QColor(56, 211, 159),   // green
        QColor(255, 176, 58),   // amber
        QColor(167, 139, 250),  // purple
        QColor(56, 205, 222),   // cyan
        QColor(255, 96, 104),   // red
        QColor(244, 114, 182),  // pink
        QColor(250, 204, 21),   // yellow
        QColor(96, 165, 250),   // light blue
        QColor(52, 211, 153),   // emerald
    };
    const int count = int(sizeof(palette) / sizeof(palette[0]));
    const QColor color = palette[m_colors.size() % count];
    m_colors.insert(id, color);
    return color;
}

void MultiPointerView::addTrack(int id, const QPointF &pos, qreal pressure)
{
    Track track;
    track.pos = pos;
    track.pressure = pressure;
    m_tracks.insert(id, track);
    m_colors.insert(id, colorFor(id));
    m_seenIds.insert(id);
    m_lastDrawn.insert(id, pos);
    ++m_pressCount;

    // A committed dot marks the start of this contact's trail.
    ensureScene();
    if (!m_scene.isNull()) {
        QPainter painter(&m_scene);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorFor(id));
        painter.drawEllipse(pos, 2.5, 2.5);
    }
}

void MultiPointerView::drawSceneSegment(int id, const QPointF &to)
{
    ensureScene();
    if (m_scene.isNull()) {
        m_lastDrawn.insert(id, to);
        return;
    }

    const QPointF from = m_lastDrawn.contains(id)
            ? m_lastDrawn.value(id) : to;
    if (QLineF(from, to).length() > 0.3) {
        QPainter painter(&m_scene);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(colorFor(id), 4.0, Qt::SolidLine,
                            Qt::RoundCap, Qt::RoundJoin));
        painter.drawLine(from, to);
        queueDirty(QRectF(from, to).normalized().adjusted(-6.0, -6.0,
                                                          6.0, 6.0));
    }
    m_lastDrawn.insert(id, to);
}

void MultiPointerView::moveTrack(int id, const QPointF &pos,
                                 qreal pressure, bool append)
{
    QHash<int, Track>::iterator it = m_tracks.find(id);
    if (it == m_tracks.end())
        return;

    if (append)
        drawSceneSegment(id, pos);

    Track &track = it.value();
    track.pos = pos;
    track.pressure = pressure;
}

void MultiPointerView::removeTrack(int id, const QPointF &pos)
{
    if (!m_tracks.contains(id))
        return;

    // Commit the final segment so the trail reaches the lift point.
    drawSceneSegment(id, pos);
    m_lastDrawn.remove(id);
    m_tracks.remove(id);
    ++m_releaseCount;
}

void MultiPointerView::queueDirty(const QRectF &rect)
{
    if (m_updatePending)
        m_pendingRect = m_pendingRect.united(rect);
    else
        m_pendingRect = rect;
    m_updatePending = true;
}

void MultiPointerView::requestRepaint()
{
    m_updatePending = true;
    if (!m_refreshTimer->isActive())
        m_refreshTimer->start();
}

QRectF MultiPointerView::pointVisualRect(const QPointF &pos) const
{
    return QRectF(pos.x() - 80.0, pos.y() - 80.0, 160.0, 160.0);
}

QRectF MultiPointerView::hudRect() const
{
    return QRectF(0.0, 0.0, 380.0, 250.0);
}

void MultiPointerView::snapshotAndUpdate(bool full)
{
    QHash<int, FramePoint> next;
    for (QHash<int, Track>::const_iterator it = m_tracks.constBegin();
         it != m_tracks.constEnd(); ++it) {
        FramePoint point;
        point.pos = it.value().pos;
        point.pressure = it.value().pressure;
        next.insert(it.key(), point);
    }

    if (full) {
        // Discrete event (press/release/cancel): repaint immediately.
        m_frameTracks = next;
        m_pendingRect = QRectF();
        m_updatePending = false;
        m_lastHudMs = m_clock.elapsed();
        m_refreshTimer->stop();
        update();
        return;
    }

    QRectF damage = m_pendingRect;
    m_pendingRect = QRectF();
    m_updatePending = false;

    // Erase the previous snapshot's circles and reserve the new ones,
    // so the marker is always inside this frame's dirty region.
    for (QHash<int, FramePoint>::const_iterator it = m_frameTracks.constBegin();
         it != m_frameTracks.constEnd(); ++it) {
        damage |= pointVisualRect(it.value().pos);
    }
    for (QHash<int, FramePoint>::const_iterator it = next.constBegin();
         it != next.constEnd(); ++it) {
        damage |= pointVisualRect(it.value().pos);
    }

    const qint64 now = m_clock.elapsed();
    if (now - m_lastHudMs >= qint64(kHudRefreshMs)) {
        damage |= hudRect();
        m_lastHudMs = now;
    }

    m_frameTracks = next;
    if (!damage.isEmpty())
        update(damage.toAlignedRect().adjusted(-2, -2, 2, 2));
}

void MultiPointerView::handleTouch(QTouchEvent *event)
{
    if (event->type() == QEvent::TouchCancel) {
        ++m_cancelCount;
        m_tracks.clear();
        m_lastDrawn.clear();
        snapshotAndUpdate(true);
        return;
    }

    const QList<QTouchEvent::TouchPoint> points = event->touchPoints();
    bool structureChanged = false;

    for (const QTouchEvent::TouchPoint &point : points) {
        const int id = point.id();
        switch (point.state()) {
        case Qt::TouchPointPressed:
            if (m_tracks.contains(id)) {
                ++m_duplicatePresses;
                moveTrack(id, point.pos(), point.pressure(), false);
            } else {
                addTrack(id, point.pos(), point.pressure());
                structureChanged = true;
            }
            break;
        case Qt::TouchPointMoved:
            if (m_tracks.contains(id)) {
                moveTrack(id, point.pos(), point.pressure(), true);
            } else {
                addTrack(id, point.pos(), point.pressure());
                structureChanged = true;
            }
            break;
        case Qt::TouchPointStationary:
            if (m_tracks.contains(id))
                moveTrack(id, point.pos(), point.pressure(), false);
            break;
        case Qt::TouchPointReleased:
            if (m_tracks.contains(id)) {
                removeTrack(id, point.pos());
                structureChanged = true;
            }
            break;
        }
    }

    m_maxActive = qMax(m_maxActive, m_tracks.size());

    if (event->type() == QEvent::TouchBegin
            || event->type() == QEvent::TouchEnd
            || structureChanged) {
        // Press/lift must be visible at once; moves are merged below.
        snapshotAndUpdate(true);
    } else {
        requestRepaint();
    }
}

void MultiPointerView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_tracks.clear();   // desktop: one pointer at a time
        m_lastDrawn.clear();
        addTrack(m_mouseId, event->pos(), 1.0);
        m_maxActive = qMax(m_maxActive, 1);
        snapshotAndUpdate(true);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void MultiPointerView::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton) {
        moveTrack(m_mouseId, event->pos(), 1.0, true);
        requestRepaint();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void MultiPointerView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        removeTrack(m_mouseId, event->pos());
        snapshotAndUpdate(true);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void MultiPointerView::paintContent(QPainter &painter)
{
    const QRectF clip = QRectF(paintRegion());

    // One opaque scene blit of the dirty region: background + committed
    // trail segments.  Source is a plain copy (no alpha blending).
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

    for (QHash<int, FramePoint>::const_iterator it = m_frameTracks.constBegin();
         it != m_frameTracks.constEnd(); ++it) {
        const int id = it.key();
        const QPointF pos = it.value().pos;
        if (!pointVisualRect(pos).intersects(clip))
            continue;

        const QColor color = colorFor(id);
        const qreal pressure = Theme::clamp(it.value().pressure, 0.0, 1.0);
        const qreal radius = 32.0 + pressure * 18.0;

        QColor fill = color;
        fill.setAlpha(50);
        painter.setPen(QPen(color, 3.0));
        painter.setBrush(fill);
        painter.drawEllipse(pos, radius, radius);

        painter.setFont(Theme::font(17, true));
        painter.setPen(Qt::white);
        painter.drawText(QRectF(pos.x() - radius, pos.y() - radius,
                                radius * 2.0, radius * 2.0),
                         Qt::AlignCenter, QStringLiteral("触点 %1").arg(id));
    }

    if (hudRect().intersects(clip)) {
        const int active = m_frameTracks.size();
        QStringList hud;
        hud << QStringLiteral("多指轨迹测试")
            << QStringLiteral("当前触点：%1").arg(active)
            << QStringLiteral("同时最多：%1").arg(m_maxActive)
            << QStringLiteral("按下：%1").arg(m_pressCount)
            << QStringLiteral("抬起：%1").arg(m_releaseCount)
            << QStringLiteral("触点 ID 数：%1").arg(m_seenIds.size())
            << QStringLiteral("取消：%1").arg(m_cancelCount);
        if (m_duplicatePresses > 0) {
            hud << QStringLiteral("重复按下：%1（异常）")
                   .arg(m_duplicatePresses);
        }
        drawHud(painter, hud);
    }

    if (QRectF(0.0, height() - 90.0, width(), 90.0).intersects(clip)) {
        if (m_cancelCount > 0) {
            drawBottomHint(painter,
                           QStringLiteral("检测到 %1 次 TouchCancel："
                                          "请检查触摸驱动或权限")
                           .arg(m_cancelCount),
                           Theme::red());
        } else if (m_maxActive >= 2) {
            drawBottomHint(painter,
                           QStringLiteral("通过：检测到多点触摸 "
                                          "（最多 %1 指同时）")
                           .arg(m_maxActive),
                           Theme::green());
        } else {
            drawBottomHint(painter,
                           QStringLiteral("请同时用 2 / 5 / 10 根手指触摸"
                                          "屏幕"),
                           Theme::amber());
        }
    }
}
