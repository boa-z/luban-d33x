/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_cube_touch - touch/mouse driven cube view.
 *
 * Horizontal drag turns the cube (yaw), vertical drag tilts it (pitch).
 * Releasing with speed keeps the spin for a moment (inertia), and a
 * double tap restores the initial view. The mouse path is kept for
 * desktop runs; on the board the touch path is used.
 */

#ifndef AIC_CUBE_VIEW_H
#define AIC_CUBE_VIEW_H

#include "cuberenderer.h"

#include <QElapsedTimer>
#include <QPointF>
#include <QString>
#include <QWidget>

class QHideEvent;
class QMouseEvent;
class QTimer;
class QTouchEvent;

class CubeView : public QWidget
{
public:
    explicit CubeView(QWidget *parent = nullptr);
    ~CubeView() override;

    // |imageDir| is tried first; then <appdir>/images, <appdir>, and the
    // installed test-qt5-plugins / aic-touch-test image directories.
    // Missing files are replaced by generated face textures.
    void loadTextures(const QString &imageDir = QString());

    void resetView();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void handleTouch(QTouchEvent *event);
    // Stop inertia and clear the drag/touch-id state.  Safe in any state;
    // used by Reset, hideEvent and stale-sequence recovery.
    void cancelDrag();
    void beginDrag(const QPointF &pos);
    void dragTo(const QPointF &pos);
    void endDrag(bool startInertia);
    void clampPitch();
    void normalizeYaw();
    void tickInertia();

    QImage fallbackFace(int face) const;
    void paintHud(QPainter &painter);

    CubeRenderer m_renderer;
    QTimer *m_inertiaTimer = nullptr;
    QTimer *m_fpsTimer = nullptr;
    QElapsedTimer m_clock;

    qreal m_angleX = 20.0;
    qreal m_angleY = 30.0;
    qreal m_velocityX = 0.0;   // degrees per second
    qreal m_velocityY = 0.0;

    bool m_dragging = false;
    int m_touchId = -1;
    QPointF m_lastPos;
    QPointF m_pressPos;
    qreal m_dragDistance = 0.0;
    qint64 m_lastMoveMs = 0;

    qint64 m_lastTapMs = -1000000;
    QPointF m_lastTapPos;

    quint64 m_frames = 0;
    qreal m_fps = 0.0;
    QString m_textureNote;
};

#endif // AIC_CUBE_VIEW_H
