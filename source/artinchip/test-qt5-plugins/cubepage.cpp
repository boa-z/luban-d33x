/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "cubepage.h"
#include "cubelabel.h"
#include "imagecache.h"

#include <QVBoxLayout>
#include <QTimer>
#include <QtMath>

CubePage::CubePage(ImageCache &cache, QWidget *parent)
    : QWidget(parent)
    , m_cache(cache)
{
    // The window is translucent: this page has to paint its own
    // background, or the cube would sit on whatever the last page left.
    setAutoFillBackground(true);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_cube = new CubeLabel(this);
    m_cube->setAlignment(Qt::AlignCenter);
    // A vertex projects at most focal/sqrt(2) from the centre, so
    // 0.62 keeps the whole cube inside the page at every angle; the
    // 0.85 the test row uses overflows and gets clipped by the edge.
    m_cube->setFocalFactor(0.62);
    layout->addWidget(m_cube);

    m_animTimer = new QTimer(this);
    connect(m_animTimer, &QTimer::timeout, this, &CubePage::tick);

    m_statusTimer = new QTimer(this);
    m_statusTimer->setInterval(1000);
    connect(m_statusTimer, &QTimer::timeout, this, &CubePage::updateStatus);
}

void CubePage::loadFaces(const QString &imageDir)
{
    // One texture per face: every side is individually recognisable, so a
    // wrong orientation or a mis-mapped face is obvious at a glance. Each
    // QImage is a refcounted handle, held by the label from here on, so an
    // eviction from the shared cache cannot drop the backing dma-buf while
    // the cube is still drawing it.
    static const char *kFaces[6] = {
        "cube_front.png", "cube_back.png", "cube_right.png",
        "cube_left.png", "cube_top.png", "cube_bottom.png",
    };
    for (int i = 0; i < 6; i++) {
        const QImage face = m_cache.load(imageDir + QLatin1String(kFaces[i]));
        m_cube->setFaceImage(i, face);
    }

    m_animTimer->start(qMax(1, qRound(1000.0 / m_fps)));
}

void CubePage::setFps(int fps)
{
    if (fps < 1 || fps > kMaxFps)
        return;
    m_fps = fps;
    if (m_animTimer->isActive())
        m_animTimer->start(qMax(1, qRound(1000.0 / m_fps)));
}

void CubePage::setActive(bool active)
{
    if (active) {
        m_frames = m_cube->paintCount();
        m_clock.restart();
        updateStatus();
        m_statusTimer->start();
    } else {
        m_statusTimer->stop();
    }
}

void CubePage::tick()
{
    // 0.55 degrees per 33 ms tick, scaled by the interval actually in
    // use: the frame rate is a knob, the rotation speed is not.
    const qreal step = m_animTimer->interval() / 33.0;

    // The yaw sweeps a full turn while the tilt oscillates inside
    // 25..45 degrees, so two or three faces stay foreshortened and
    // none of them is ever the only thing on screen.
    m_angleY += 0.55 * step;
    if (m_angleY >= 360.0)
        m_angleY -= 360.0;
    m_angleX = 35.0 + 10.0 * qSin(qDegreesToRadians(m_angleY) * 0.5);

    // Slow roll in the image plane: makes the silhouette rock like
    // a tumbling solid, without touching which faces are visible.
    m_roll += 0.19 * step;
    if (m_roll >= 360.0)
        m_roll -= 360.0;

    m_cube->setRotation(m_angleX, m_angleY,
                        12.0 * qSin(qDegreesToRadians(m_roll)));
}

void CubePage::updateStatus()
{
    const qint64 ms = m_clock.restart();
    const quint64 frames = m_cube->paintCount();
    const qreal fps = ms > 0 ? (frames - m_frames) * 1000.0 / ms : 0.0;
    m_frames = frames;
    // The text is drawn inside the cube's own paint, which already
    // runs once per frame, so keeping it current costs no repaint.
    m_cube->setOverlayText(QStringLiteral("tilt=%1 yaw=%2 fps=%3")
                               .arg(m_angleX, 0, 'f', 1)
                               .arg(m_angleY, 0, 'f', 1)
                               .arg(fps, 0, 'f', 1));
}
