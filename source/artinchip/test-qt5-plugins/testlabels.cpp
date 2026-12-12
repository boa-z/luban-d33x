/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "testlabels.h"

#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>

void ImageLabel::setQImage(const QImage &img)
{
    m_img = img;
    update();
}

void ImageLabel::paintEvent(QPaintEvent *ev)
{
    QLabel::paintEvent(ev);
    if (!m_img.isNull()) {
        QPainter p(this);
        QRect r = contentsRect();
        p.setClipRect(r);
        p.drawImage(r.center().x() - m_img.width() / 2,
                    r.center().y() - m_img.height() / 2, m_img);
    }
}

void ScaleLabel::setQImage(const QImage &img, qreal scale)
{
    m_img = img;
    m_scale = scale;
    update();
}

void ScaleLabel::paintEvent(QPaintEvent *ev)
{
    // Draw scaled image first, then label text/background on top
    if (!m_img.isNull()) {
        qreal w = m_img.width() * m_scale;
        qreal h = m_img.height() * m_scale;
        QRect r = contentsRect();
        QRectF dstRect(r.center().x() - w / 2.0, r.center().y() - h / 2.0, w, h);

        QPainter p(this);
        p.setClipRect(r);
        p.drawImage(dstRect, m_img, QRectF(0, 0, m_img.width(), m_img.height()));
    }
    QLabel::paintEvent(ev);
}

void RotateLabel::setQImage(const QImage &img, qreal angle)
{
    m_img = img;
    m_angle = angle;
    update();
}

void RotateLabel::paintEvent(QPaintEvent *ev)
{
    // Draw rotated image first, then label text/background on top
    if (!m_img.isNull()) {
        QRect r = contentsRect();
        QPainter p(this);
        p.setClipRect(r);
        p.translate(r.center());
        p.rotate(m_angle);
        p.drawImage(QPointF(-m_img.width() / 2.0, -m_img.height() / 2.0),
                    m_img);
    }
    QLabel::paintEvent(ev);
}

void PathLabel::paintEvent(QPaintEvent *ev)
{
    QRect r = contentsRect();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setClipRect(r);

    // Heart shape centered in the label
    const qreal w = qMin(r.width(), r.height()) * 0.7;
    const qreal x0 = r.center().x() - w / 2.0;
    const qreal y0 = r.center().y() - w / 2.0;

    QPainterPath path(QPointF(x0 + w / 2.0, y0 + w));
    path.cubicTo(x0 - w * 0.6, y0 + w * 0.35,
                 x0 - w * 0.35, y0 - w * 0.25,
                 x0 + w / 2.0, y0 + w * 0.3);
    path.cubicTo(x0 + w * 1.35, y0 - w * 0.25,
                 x0 + w * 1.6, y0 + w * 0.35,
                 x0 + w / 2.0, y0 + w);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(230, 60, 90));
    p.drawPath(path);
    p.end();

    QLabel::paintEvent(ev);
}

void GradientLabel::paintEvent(QPaintEvent *ev)
{
    QRect r = contentsRect().adjusted(16, 16, -16, -16);
    QPainter p(this);
    p.setClipRect(contentsRect());

    QLinearGradient lg(r.topLeft(), r.bottomRight());
    lg.setColorAt(0.0, QColor(20, 90, 240));
    lg.setColorAt(0.5, QColor(0, 220, 180));
    lg.setColorAt(1.0, QColor(240, 200, 20));
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(lg));
    p.drawRect(r);
    p.end();

    QLabel::paintEvent(ev);
}
