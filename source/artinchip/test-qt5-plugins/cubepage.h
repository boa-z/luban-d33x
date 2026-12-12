/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef CUBEPAGE_H
#define CUBEPAGE_H

#include <QWidget>
#include <QElapsedTimer>

class CubeLabel;
class ImageCache;
class QTimer;

// Dedicated page for the projective cube: nothing but the cube, as large
// as the page allows, with a one-line status readout in the corner.
//
// The page owns its animation -- the six face textures, the angles they
// are drawn at and the timer that advances them -- so the window only has
// to say where the textures are and whether the page is on screen.
class CubePage : public QWidget
{
    Q_OBJECT
public:
    // |cache| is shared with the test page (one byte budget for the whole
    // app), and must outlive this page.
    explicit CubePage(ImageCache &cache, QWidget *parent = nullptr);

    static constexpr int kDefaultFps = 30;
    static constexpr int kMaxFps = 240;

    // Loads the cube_*.png textures from |imageDir| and starts the
    // animation. Called once, before the first paint.
    void loadFaces(const QString &imageDir);

    // Update rate of the animation. The rotation speed is unchanged: the
    // angles advance per tick, scaled by the interval actually in use.
    void setFps(int fps);
    int fps() const { return m_fps; }

    // Sampling runs only while the page is on screen: a hidden page does
    // not repaint, so its frame count would read as a stall.
    void setActive(bool active);

private slots:
    void tick();
    void updateStatus();

private:
    ImageCache &m_cache;
    CubeLabel *m_cube;
    QTimer *m_animTimer;
    QTimer *m_statusTimer;
    QElapsedTimer m_clock;
    quint64 m_frames = 0;
    qreal m_angleX = 20.0;
    qreal m_angleY = 0.0;
    qreal m_roll = 0.0;
    int m_fps = kDefaultFps;
};

#endif // CUBEPAGE_H
