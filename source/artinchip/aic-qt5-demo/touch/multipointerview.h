/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_touch_suite - simultaneous multi-finger test.
 *
 * Follows the FB+GE2D guidelines: static background and committed trail
 * segments live in one opaque QPixmap scene; each frame blits only the
 * dirty region with CompositionMode_Source.  The touch circles are drawn
 * from a per-frame snapshot, merged at ~30 fps (ten fingers mean ten
 * CPU ellipse/text fallbacks per frame), with the HUD text at 10 Hz.
 */

#ifndef AIC_MULTIPOINTERVIEW_H
#define AIC_MULTIPOINTERVIEW_H

#include "testview.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSet>

class QMouseEvent;
class QTimer;

class MultiPointerView : public TestView
{
public:
    explicit MultiPointerView(QWidget *parent = nullptr);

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
    struct Track
    {
        QPointF pos;
        qreal pressure = 1.0;
    };

    struct FramePoint
    {
        QPointF pos;
        qreal pressure = 1.0;
    };

    QColor colorFor(int id);
    void addTrack(int id, const QPointF &pos, qreal pressure);
    void moveTrack(int id, const QPointF &pos, qreal pressure, bool append);
    void removeTrack(int id, const QPointF &pos);

    void ensureScene();
    void resetScene();
    void drawSceneSegment(int id, const QPointF &to);
    void queueDirty(const QRectF &rect);
    void requestRepaint();
    void snapshotAndUpdate(bool full);
    QRectF pointVisualRect(const QPointF &pos) const;
    QRectF hudRect() const;

    QPixmap m_scene;        // background + committed trail segments

    QHash<int, Track> m_tracks;           // live contacts
    QHash<int, QPointF> m_lastDrawn;      // per-id scene end point
    QHash<int, FramePoint> m_frameTracks; // snapshot used by this frame
    QHash<int, QColor> m_colors;
    QSet<int> m_seenIds;

    QRectF m_pendingRect;
    bool m_updatePending = false;
    qint64 m_lastHudMs = 0;

    int m_maxActive = 0;
    int m_pressCount = 0;
    int m_releaseCount = 0;
    int m_cancelCount = 0;
    int m_duplicatePresses = 0;
    int m_mouseId = 1000;

    QElapsedTimer m_clock;
    QTimer *m_refreshTimer = nullptr;
};

#endif // AIC_MULTIPOINTERVIEW_H
