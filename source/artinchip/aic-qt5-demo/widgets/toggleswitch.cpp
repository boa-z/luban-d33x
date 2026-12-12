/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "toggleswitch.h"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

#include "theme/thememanager.h"
#include "theme/tokens.h"

namespace {

constexpr int kTrackWidth = 60;
constexpr int kTrackHeight = 32;
/* Knob margin inside the track. */
constexpr int kKnobInset = 4;
constexpr int kSlideMs = 140;

} // namespace

ToggleSwitch::ToggleSwitch(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(kTrackWidth, Aic::Metrics::TouchTarget);
}

void ToggleSwitch::setChecked(bool on)
{
    if (m_on == on)
        return;

    m_on = on;
    emit toggled(m_on);

    const qreal target = on ? 1.0 : 0.0;

    if (!ThemeManager::instance().animationsEnabled()) {
        m_pos = target;
        update();
        return;
    }

    if (!m_slide) {
        m_slide = new QVariantAnimation(this);
        m_slide->setDuration(kSlideMs);
        connect(m_slide, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) {
                    m_pos = value.toReal();
                    update();
                });
    }

    m_slide->stop();
    m_slide->setStartValue(m_pos);
    m_slide->setEndValue(target);
    m_slide->start();
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    const QRectF track(0.0, (height() - kTrackHeight) / 2.0, width(),
                       kTrackHeight);
    const qreal radius = kTrackHeight / 2.0;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);

    /* A flat two-stop gradient rather than a solid brush: on this engine a
     * filled rounded path with a solid brush rasterizes as a band along the
     * top edge. */
    const QColor pill = m_on ? p.accent : p.border;
    QLinearGradient fill(track.topLeft(), track.bottomLeft());
    fill.setColorAt(0.0, pill);
    fill.setColorAt(1.0, pill);
    QPainterPath path;
    path.addRoundedRect(track, radius, radius);
    painter.fillPath(path, fill);

    const qreal knobRadius = radius - kKnobInset;
    const QPointF centre(track.left() + radius + m_pos * (width() - kTrackHeight),
                         track.center().y());
    painter.setBrush(m_on ? p.ink : p.text3);
    painter.drawEllipse(centre, knobRadius, knobRadius);
}

void ToggleSwitch::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !rect().contains(event->pos())) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    setChecked(!isChecked());
    event->accept();
}
