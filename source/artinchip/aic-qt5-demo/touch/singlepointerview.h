/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_touch_suite - single finger trail and coordinate test.
 *
 * The trail is rasterized once into an opaque QPixmap scene (background
 * + already drawn segments).  Each frame only copies the damaged part of
 * that scene, so frame cost does not grow with the trail length; this is
 * the same approach as aic_rotation_suite's Drag page and avoids
 * re-rasterizing hundreds of polyline segments per frame on GE2D.
 */

#ifndef AIC_SINGLEPOINTERVIEW_H
#define AIC_SINGLEPOINTERVIEW_H

#include "testview.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSet>

class QMouseEvent;
class QTimer;

class SinglePointerView : public TestView
{
public:
    explicit SinglePointerView(QWidget *parent = nullptr);

    void reset() override;
    void clearActive() override;

protected:
    bool paintsOwnBackground() const override { return true; }
    bool paintsHintPanel() const override { return false; }

    void handleTouch(QTouchEvent *event) override;
    void paintContent(QPainter &painter) override;

    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void beginTracking(int id, const QPointF &pos, qreal pressure);
    void updateTracking(const QPointF &pos, qreal pressure);
    void endTracking(const QPointF &pos, bool cancelled);

    void ensureScene();
    void resetScene();
    void drawSceneSegment(const QPointF &to);
    void flushPendingUpdate();
    void queueDirty(const QRectF &rect);
    QRectF pointVisualRect(const QPointF &pos) const;
    QRectF hudRect() const;

    QPixmap m_scene;        // background + committed trail (one per page)

    QPointF m_current;
    QPointF m_lastMovePos;
    QPointF m_lastDrawnPoint;   // last point rasterized into m_scene
    QPointF m_framePoint;       // marker position used by the last frame
    QPointF m_pendingPoint;     // latest sample awaiting a frame

    int m_activeId = -1;
    int m_lastId = -1;
    bool m_active = false;
    bool m_finished = false;
    bool m_cancelled = false;
    bool m_hasFramePoint = false;
    qreal m_pressure = 0.0;
    qreal m_travel = 0.0;       // path length, drives the trail colour
    int m_moves = 0;
    qreal m_maxSpeed = 0.0;
    qint64 m_pressMs = 0;
    qint64 m_durationMs = 0;
    qint64 m_lastMoveMs = 0;
    QSet<int> m_extraIds;

    // Partial repaint: touch moves accumulate a dirty region; a ~60 Hz
    // timer flushes it so a burst of input events cannot force one
    // full-screen repaint per event.
    QRectF m_pendingRect;
    bool m_updatePending = false;
    qint64 m_lastHudMs = 0;

    QElapsedTimer m_clock;
    QTimer *m_refreshTimer = nullptr;
};

#endif // AIC_SINGLEPOINTERVIEW_H
