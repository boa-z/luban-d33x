/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef CUBELABEL_H
#define CUBELABEL_H

#include <QLabel>
#include <QImage>
#include <QString>

// Rotating textured cube. Each face is a QTransform with a perspective
// row built by quadToQuad(), so the hardware maps it through
// artvg_projective on platforms with the ArtVG engine (other platforms
// fall back to the raster path automatically).
class CubeLabel : public QLabel
{
    Q_OBJECT
public:
    using QLabel::QLabel;

    void setFaceImage(int face, const QImage &img);

    // tilt/yaw orient the cube; roll turns it in the image plane only.
    void setRotation(qreal angleX, qreal angleY, qreal roll = 0.0);

    // Cube size as a fraction of min(width, height). The furthest a vertex
    // can project is focal/sqrt(2) from the centre, so anything above
    // 0.707 makes the cube leave its own widget at some angles and get
    // cut off by the clip.
    void setFocalFactor(qreal factor) { m_focalFactor = factor; }

    // Frames drawn so far, for the status line's fps readout.
    quint64 paintCount() const { return m_paintCount; }

    void setOverlayText(const QString &text) { m_overlayText = text; }

protected:
    void paintEvent(QPaintEvent *ev) override;

private:
    QImage m_face[6];
    qreal m_angleX = 20.0;
    qreal m_angleY = 0.0;
    qreal m_roll = 0.0;
    qreal m_focalFactor = 0.85;   // keeps the geometry the test row always had
    quint64 m_paintCount = 0;
    QString m_overlayText;
};

#endif // CUBELABEL_H
