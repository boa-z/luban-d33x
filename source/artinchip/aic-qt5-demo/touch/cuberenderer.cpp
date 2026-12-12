/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_cube_touch - projective cube renderer.
 */

#include "cuberenderer.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPolygonF>
#include <QTransform>
#include <QVector3D>
#include <QtMath>

#include <algorithm>

// Transparent border baked into the cube face textures (CLEAR_EDGE in
// the texture generator): the quads are grown by this much so the soft
// edge lands outside the silhouette and adjacent faces overlap on their
// shared edge.
static const int kFaceClearEdge = 1;

CubeRenderer::CubeRenderer() = default;

void CubeRenderer::setFaceImage(int face, const QImage &img)
{
    if (face < 0 || face >= 6)
        return;
    m_face[face] = img;
}

void CubeRenderer::paint(QPainter &p, const QRect &rect,
                         qreal angleX, qreal angleY, qreal roll) const
{
    p.save();
    p.setClipRect(rect);

    // Background: a vertical gradient instead of a flat fill, so the
    // cube reads as an object in a space rather than a pasted sprite.
    QLinearGradient bg(rect.topLeft(), rect.bottomLeft());
    bg.setColorAt(0.0, QColor(38, 41, 48));
    bg.setColorAt(1.0, QColor(12, 13, 16));
    p.fillRect(rect, bg);

    const qreal side  = qMin(rect.width(), rect.height());
    const qreal focal = side * m_focalFactor;
    const QPointF c   = QRectF(rect).center();

    // Contact shadow: the cube's projected radius is at most
    // focal/sqrt(2), so a flat ellipse of that width sits under it.
    {
        const qreal rad = focal / qSqrt(2.0) * 0.92;
        const QRectF shadow(c.x() - rad, c.y() + rad * 0.42,
                            rad * 2.0, rad * 0.42);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 110));
        p.drawEllipse(shadow);
        p.setBrush(Qt::NoBrush);
    }

    // Camera distance in cube units. Every vertex has |z| <= sqrt(3),
    // so w = kCubeDist - z stays >= 1.27 and no quad can reach the
    // projection plane.
    const qreal kCubeDist = 3.0;

    // Skip faces that are almost edge-on: they cover almost no pixels
    // and force the engine onto the slow raster path.
    const float kMinFaceCos = 0.02f;

    const qreal rx = qDegreesToRadians(angleX);
    const qreal ry = qDegreesToRadians(angleY);
    const qreal rr = qDegreesToRadians(roll);
    const qreal sx = qSin(rx), cx = qCos(rx);
    const qreal sy = qSin(ry), cy = qCos(ry);
    const qreal sr = qSin(rr), cr = qCos(rr);

    // Key light over the viewer's left shoulder, in eye space.
    const QVector3D kLight =
        QVector3D(-0.4f, 0.5f, 0.77f).normalized();

    struct Face {
        QVector3D v[4];
        QVector3D n;
    };
    static const Face kFaces[6] = {
        // front (+z), back (-z), right (+x), left (-x), top (+y), bottom (-y)
        {{ { -1, -1,  1 }, {  1, -1,  1 }, {  1,  1,  1 }, { -1,  1,  1 } }, {  0,  0,  1 } },
        {{ {  1, -1, -1 }, { -1, -1, -1 }, { -1,  1, -1 }, {  1,  1, -1 } }, {  0,  0, -1 } },
        {{ {  1, -1,  1 }, {  1, -1, -1 }, {  1,  1, -1 }, {  1,  1,  1 } }, {  1,  0,  0 } },
        {{ { -1, -1, -1 }, { -1, -1,  1 }, { -1,  1,  1 }, { -1,  1, -1 } }, { -1,  0,  0 } },
        {{ { -1,  1,  1 }, {  1,  1,  1 }, {  1,  1, -1 }, { -1,  1, -1 } }, {  0,  1,  0 } },
        {{ { -1, -1, -1 }, {  1, -1, -1 }, {  1, -1,  1 }, { -1, -1,  1 } }, {  0, -1,  0 } },
    };

    auto rotate = [&](const QVector3D &v) {
        // R = Rz(roll) * Rx(rx) * Ry(ry), applied row-vector style.
        const QVector3D a(v.x() * cy + v.z() * sy, v.y(),
                          -v.x() * sy + v.z() * cy);
        const QVector3D b(a.x(), a.y() * cx - a.z() * sx,
                          a.y() * sx + a.z() * cx);
        return QVector3D(b.x() * cr - b.y() * sr,
                         b.x() * sr + b.y() * cr, b.z());
    };

    struct FaceDraw {
        qreal depth;
        int face;
        QVector3D n;
        QPointF pt[4];
    };
    QVector<FaceDraw> draws;

    for (int f = 0; f < 6; f++) {
        const QVector3D n = rotate(kFaces[f].n);
        const QVector3D v0 = rotate(kFaces[f].v[0]);
        const QVector3D toEye = QVector3D(0, 0, kCubeDist) - v0;
        if (QVector3D::dotProduct(n, toEye) <= 0)
            continue;
        if (QVector3D::dotProduct(n, toEye.normalized()) < kMinFaceCos)
            continue;

        FaceDraw d;
        d.face = f;
        d.n = n;
        d.depth = 0;
        bool ok = true;
        for (int i = 0; i < 4; i++) {
            const QVector3D v = rotate(kFaces[f].v[i]);
            const qreal w = kCubeDist - v.z();
            if (w < 0.2) {
                ok = false;
                break;
            }
            d.pt[i] = QPointF(c.x() + focal * v.x() / w,
                              c.y() - focal * v.y() / w);
            d.depth += w;
        }
        if (ok)
            draws.append(d);
    }

    // The hardware has no Z-buffer: paint back to front.
    std::sort(draws.begin(), draws.end(),
              [](const FaceDraw &a, const FaceDraw &b) {
                  return a.depth > b.depth;
              });

    for (const FaceDraw &d : draws) {
        const QImage &tex = m_face[d.face];
        if (tex.isNull())
            continue;

        // Centred square crop: textures are not necessarily square.
        const int tw = tex.width(), th = tex.height();
        const int s = qMin(tw, th);
        const QRectF src((tw - s) / 2.0, (th - s) / 2.0, s, s);

        QPointF ctr;
        for (int i = 0; i < 4; i++)
            ctr += d.pt[i];
        ctr /= 4.0;
        const qreal grow = 1.0 + 2.0 * kFaceClearEdge / qreal(s);

        QPolygonF srcQuad, dstQuad;
        srcQuad << QPointF(src.left(), src.top())
                << QPointF(src.right(), src.top())
                << QPointF(src.right(), src.bottom())
                << QPointF(src.left(), src.bottom());
        /* Walk the destination ring backwards: the source quad is listed
         * clockwise and the projected face comes out the other way round,
         * so the direct order lands the texture mirrored. */
        for (int i = 3; i >= 0; i--)
            dstQuad << ctr + (d.pt[i] - ctr) * grow;

        QTransform quad;
        if (!QTransform::quadToQuad(srcQuad, dstQuad, quad))
            continue;   // degenerate quad (face almost edge-on)

        const float lambert =
            qMax(0.0f, QVector3D::dotProduct(d.n, kLight));
        p.setOpacity(0.55 + 0.45 * lambert);

        p.setTransform(quad);
        p.drawImage(QRectF(0, 0, s, s), tex, src);
        p.setOpacity(1.0);
    }

    p.restore();
}
