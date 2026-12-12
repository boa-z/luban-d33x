/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "cubelabel.h"
#include "testapp.h"

#include <QPainter>
#include <QLinearGradient>
#include <QPolygonF>
#include <QTransform>
#include <QFontMetrics>
#include <QVector3D>
#include <QtMath>
#include <QDebug>

#include <algorithm>

// Transparent border baked into the cube face textures by the generator
// (CLEAR_EDGE there): the quads are grown by this much so the soft edge
// lands outside the silhouette and adjacent faces overlap on their shared
// edge. Keep the two in sync.
static const int kFaceClearEdge = 1;

void CubeLabel::setFaceImage(int face, const QImage &img)
{
    if (face < 0 || face >= 6)
        return;
    m_face[face] = img;
    if (verbose_debug()) {
        // A texture without the aicimage DMA-BUF tag can only be
        // drawn by the CPU raster path, which is what the cube needs
        // to avoid: report what each face actually received.
        bool ok = false;
        const int fd = img.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
        const quintptr addr =
            img.text(QStringLiteral("AicDmaBufAddr")).toULongLong();
        qDebug("CubeLabel: face %d %dx%d fmt=%d dmaBufFd=%d tag=%d",
               face, img.width(), img.height(), (int)img.format(),
               ok ? fd : -1,
               (int)(ok && addr ==
                     reinterpret_cast<quintptr>(img.constBits())));
    }
}

void CubeLabel::setRotation(qreal angleX, qreal angleY, qreal roll)
{
    m_angleX = angleX;
    m_angleY = angleY;
    m_roll = roll;
    update();
}

void CubeLabel::paintEvent(QPaintEvent *ev)
{
    ++m_paintCount;

    const QRect r = contentsRect();
    QPainter p(this);
    p.setClipRect(r);

    // Background: a vertical gradient instead of a flat fill, so the
    // cube reads as an object in a space rather than a pasted sprite.
    QLinearGradient bg(r.topLeft(), r.bottomLeft());
    bg.setColorAt(0.0, QColor(38, 41, 48));
    bg.setColorAt(1.0, QColor(12, 13, 16));
    p.fillRect(r, bg);

    const qreal side  = qMin(r.width(), r.height());
    const qreal focal = side * m_focalFactor;
    const QPointF c   = QRectF(r).center();

    // Contact shadow: the cube's projected radius is at most
    // focal/sqrt(2), so a flat ellipse of that width sits under it.
    // Drawn before the faces so they land on top of it.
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

    // Cosine of the angle between a face normal and the view
    // direction below which the face is skipped: see the near-edge-on
    // culling comment in the face loop.
    const float kMinFaceCos = 0.02f;

    const qreal rx = qDegreesToRadians(m_angleX);
    const qreal ry = qDegreesToRadians(m_angleY);
    const qreal rr = qDegreesToRadians(m_roll);
    const qreal sx = qSin(rx), cx = qCos(rx);
    const qreal sy = qSin(ry), cy = qCos(ry);
    const qreal sr = qSin(rr), cr = qCos(rr);

    // Key light over the viewer's left shoulder, in eye space.
    const QVector3D kLight =
        QVector3D(-0.4f, 0.5f, 0.77f).normalized();

    // A face with its four texture corners (top-left, top-right,
    // bottom-right, bottom-left as seen from outside) and its outward
    // normal, in cube-local coordinates.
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
        // The roll comes last so it turns the picture in the view
        // plane and leaves the view direction -- and therefore which
        // faces are visible -- untouched: (0,0,1)*Rz^-1 is (0,0,1).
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
        QVector3D n;      // eye-space normal, for shading
        QPointF pt[4];
    };
    QVector<FaceDraw> draws;

    for (int f = 0; f < 6; f++) {
        const QVector3D n = rotate(kFaces[f].n);
        const QVector3D v0 = rotate(kFaces[f].v[0]);
        const QVector3D toEye = QVector3D(0, 0, kCubeDist) - v0;
        // Back-face culling: a convex solid only shows the faces whose
        // outward normal points towards the eye.
        if (QVector3D::dotProduct(n, toEye) <= 0)
            continue;
        // Near-edge-on culling. Such a face covers almost no pixels,
        // but once its vanishing line falls inside its bounding box no
        // LUT can express the mapping, and the engine hands the quad
        // to Qt's software rasterizer at about ten times the cost.
        // The threshold is a visual choice: at 0.02 the face is down
        // to 2% of its width, a few pixels. Raise it to cull earlier
        // (cheaper, but the face disappears sooner).
        if (QVector3D::dotProduct(n, toEye.normalized()) < kMinFaceCos)
            continue;

        FaceDraw d;
        d.face = f;
        d.n = n;
        d.depth = 0;
        bool ok = true;
        for (int i = 0; i < 4; i++) {
            const QVector3D v = rotate(kFaces[f].v[i]);
            const qreal w = kCubeDist - v.z();   // eye-space depth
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

    // The hardware has no Z-buffer: paint back to front. Culling alone
    // already suffices for a convex solid; the sort keeps the demo
    // correct if a face is ever added or the winding changes.
    std::sort(draws.begin(), draws.end(),
              [](const FaceDraw &a, const FaceDraw &b) {
                  return a.depth > b.depth;
              });

    for (const FaceDraw &d : draws) {
        const QImage &tex = m_face[d.face];
        if (tex.isNull())
            continue;

        // Centred square crop: the shared pattern textures are not
        // square and stretching them over a face would look wrong.
        const int tw = tex.width(), th = tex.height();
        const int s = qMin(tw, th);
        const QRectF src((tw - s) / 2.0, (th - s) / 2.0, s, s);

        // The textures carry a kFaceClearEdge-wide transparent border
        // (see CLEAR_EDGE in the generator). Growing the quad by that
        // many texels does two things: the fade lands outside the real
        // silhouette instead of eating into it, and the two faces
        // meeting on a cube edge overlap by exactly that ring, so each
        // covers the other's fade instead of leaving a seam.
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
        for (int i = 0; i < 4; i++)
            dstQuad << ctr + (d.pt[i] - ctr) * grow;

        QTransform quad;
        if (!QTransform::quadToQuad(srcQuad, dstQuad, quad))
            continue;   // degenerate quad (face almost edge-on)

        // Shading: one fixed light in eye space, so faces brighten and
        // darken as the cube turns -- the cheapest cue that this is a
        // solid and not three flat sprites. The engine turns a
        // non-unity opacity into a constant source alpha, and each
        // face blends against the background it is drawn on.
        const float lambert =
            qMax(0.0f, QVector3D::dotProduct(d.n, kLight));
        p.setOpacity(0.55 + 0.45 * lambert);

        p.setTransform(quad);
        p.drawImage(QRectF(0, 0, s, s), tex, src);
        p.setOpacity(1.0);

        // No outline here on purpose: a stroked quad sits right on the
        // edge and would paint over the soft border the textures carry
        // (the fully transparent RING pixels), which is the only
        // anti-aliasing the hardware gives us. A thin stroke would also
        // stair-step itself.
    }

    // Status text goes through the raster fallback, which flushes and
    // waits for the queued hardware ops before it writes, so it lands
    // on top of the faces. The last face left a projective transform
    // in the painter; drop it or the text would be mapped by it too.
    if (!m_overlayText.isEmpty()) {
        p.resetTransform();
        const QFontMetrics fm(p.font());
        const int pad = 6;
        const int textW = fm.width(m_overlayText);   // Qt 5.7 has no horizontalAdvance()
        const QRect box(r.right() - textW - 2 * pad, r.top() + 6,
                        textW + 2 * pad, fm.height() + 2 * pad);
        // Opaque on purpose: an alpha fill would drag the status box
        // through the engine's alpha-blend path for no benefit.
        p.fillRect(box, QColor(17, 17, 20));
        p.setPen(QColor(160, 220, 160));
        p.drawText(box, Qt::AlignCenter, m_overlayText);
    }

    // The base class opens its own QPainter. Starting it while ours
    // is still alive begins a second session on the same paint
    // engine, and a session that begins without ending the previous
    // one discards the ops that one queued -- the projective faces
    // would never reach the hardware.
    p.end();
    QLabel::paintEvent(ev);
}
