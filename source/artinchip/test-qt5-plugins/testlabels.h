/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef TESTLABELS_H
#define TESTLABELS_H

#include <QLabel>
#include <QImage>

// The small widgets the test page draws with, one paint-engine path each.
// Every one of them can end up on the raster fallback, where Qt reads the
// pixels through the CPU: the QImage handle is kept as a member so the
// shared cache cannot evict the backing dma-buf while a repaint is still
// reading it.

// Draws QImage directly (bypasses QPixmap copy).
class ImageLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;
    void setQImage(const QImage &img);

protected:
    void paintEvent(QPaintEvent *ev) override;

private:
    QImage m_img;
};

// Draws QImage scaled via drawImage(dstRect, srcRect). Avoids
// QPainter::scale() because it causes Qt to convert Format_ARGB32 to
// Format_ARGB32_Premultiplied, losing DMA-BUF metadata and falling back to
// CPU.
class ScaleLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;
    void setQImage(const QImage &img, qreal scale);

protected:
    void paintEvent(QPaintEvent *ev) override;

private:
    QImage m_img;
    qreal m_scale = 1.0;
};

// Draws QImage rotated via QPainter::rotate().
class RotateLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;
    void setQImage(const QImage &img, qreal angle);

protected:
    void paintEvent(QPaintEvent *ev) override;

private:
    QImage m_img;
    qreal m_angle = 0.0;
};

// Fills a heart-shaped QPainterPath (cubic bezier curves).
class PathLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;

protected:
    void paintEvent(QPaintEvent *ev) override;
};

// Fills a linear gradient rect.
class GradientLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;

protected:
    void paintEvent(QPaintEvent *ev) override;
};

#endif // TESTLABELS_H
