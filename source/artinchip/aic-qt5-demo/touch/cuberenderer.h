/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_cube_touch - projective cube renderer.
 *
 * Adapted from test-qt5-plugins/cubelabel.cpp: each face is projected by
 * QTransform::quadToQuad() (the aicdisplay ArtVG engine maps it through
 * artvg_projective; other engines fall back to the raster path), culled
 * back-to-front so no Z-buffer is needed.
 *
 * The renderer has no input state: callers pass the angles to paint at,
 * which keeps the touch/pointer handling in CubeView.
 */

#ifndef AIC_CUBE_RENDERER_H
#define AIC_CUBE_RENDERER_H

#include <QImage>
#include <QRect>

class QPainter;

class CubeRenderer
{
public:
    CubeRenderer();

    void setFaceImage(int face, const QImage &img);

    // Cube size as a fraction of min(width, height). A vertex projects
    // at most focal/sqrt(2) from the centre, so keep it <= 0.707 to stay
    // inside the widget at every angle.
    // angleX = pitch, angleY = yaw, roll = image-plane rotation.
    void paint(QPainter &painter, const QRect &rect,
               qreal angleX, qreal angleY, qreal roll = 0.0) const;

private:
    QImage m_face[6];
    qreal m_focalFactor = 0.62;
};

#endif // AIC_CUBE_RENDERER_H
