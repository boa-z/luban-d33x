/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Gradient progress bar with drag-to-seek, shared by the video page and
 * the wireless network-stream page.
 */

#ifndef AIC_VIDEOPROGRESSBAR_H
#define AIC_VIDEOPROGRESSBAR_H

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QWidget>

#include <functional>

#include "theme/thememanager.h"
#include "theme/tokens.h"

class VideoProgressBar : public QWidget
{
public:
    explicit VideoProgressBar(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumHeight(24);
        setCursor(Qt::PointingHandCursor);
    }

    void setProgress(qreal value)
    {
        if (m_dragging)
            return;

        value = qBound<qreal>(0.0, value, 1.0);
        if (qFuzzyCompare(value, m_progress))
            return;

        m_progress = value;
        update();
    }

    // Committed when the gesture ends (or a simple click lands).
    void setSeekHandler(const std::function<void(qreal)> &handler)
    {
        m_handler = handler;
    }

    // Called on every scrub step while the user drags. Leave unset when
    // only the final position should reach the player (audio scrub).
    void setDragHandler(const std::function<void(qreal)> &handler)
    {
        m_dragHandler = handler;
    }

    void setDragStateHandler(const std::function<void(bool)> &handler)
    {
        m_dragStateHandler = handler;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const Aic::Palette &p = ThemeManager::instance().palette();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const qreal barHeight = 8.0;
        const qreal radius = barHeight / 2.0;
        const qreal y = (height() - barHeight) / 2.0;
        const qreal left = kInset;
        const qreal span = qMax<qreal>(1.0, width() - 2 * kInset);
        const qreal head = left + span * m_progress;

        // The unplayed track is the accent at low opacity: it reads as the
        // same control as the filled part, and unlike the neutral grey it
        // used to be it stays visible on the dark surfaces.
        QColor track = p.accent;
        track.setAlpha(isEnabled() ? 170 : 80);
        painter.setPen(Qt::NoPen);
        painter.setBrush(track);
        // Round caps are built from a plain rect plus two circles:
        // rounded-rect paths drawn from a child widget never reach the
        // screen on the ArtVG backend.
        painter.drawRect(QRectF(left + radius, y,
                                qMax<qreal>(0.0, span - barHeight),
                                barHeight));
        painter.drawEllipse(QPointF(left + radius, y + radius),
                            radius, radius);
        painter.drawEllipse(QPointF(left + span - radius, y + radius),
                            radius, radius);

        QLinearGradient fill(QPointF(left, 0), QPointF(left + span, 0));
        fill.setColorAt(0.0, p.accent);
        fill.setColorAt(1.0, p.accent2);
        painter.setBrush(fill);
        const qreal filled = qMax(barHeight, head - left);
        painter.drawRect(QRectF(left + radius, y,
                                qMax<qreal>(0.0, filled - barHeight),
                                barHeight));
        painter.drawEllipse(QPointF(left + radius, y + radius),
                            radius, radius);
        painter.drawEllipse(QPointF(left + filled - radius, y + radius),
                            radius, radius);

        QColor knob(255, 255, 255);
        if (!isEnabled())
            knob.setAlpha(120);
        painter.setBrush(knob);
        painter.drawEllipse(QPointF(head, height() / 2.0), 8, 8);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || !isEnabled()) {
            QWidget::mousePressEvent(event);
            return;
        }

        m_dragging = true;
        if (m_dragStateHandler)
            m_dragStateHandler(true);
        scrubTo(event->pos().x());
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!m_dragging) {
            QWidget::mouseMoveEvent(event);
            return;
        }

        scrubTo(event->pos().x());
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mouseReleaseEvent(event);
            return;
        }

        if (m_dragging) {
            scrubTo(event->pos().x());
            m_dragging = false;
            if (m_dragStateHandler)
                m_dragStateHandler(false);
            if (m_handler)
                m_handler(m_progress);
        }
    }

private:
    static constexpr qreal kInset = 8.0;

    void scrubTo(qreal x)
    {
        const qreal span = qMax<qreal>(1.0, width() - 2 * kInset);
        m_progress = qBound<qreal>(0.0, (x - kInset) / span, 1.0);
        update();

        if (m_dragHandler)
            m_dragHandler(m_progress);
    }

    qreal m_progress = 0.0;
    bool m_dragging = false;
    std::function<void(qreal)> m_handler;
    std::function<void(qreal)> m_dragHandler;
    std::function<void(bool)> m_dragStateHandler;
};

#endif // AIC_VIDEOPROGRESSBAR_H
