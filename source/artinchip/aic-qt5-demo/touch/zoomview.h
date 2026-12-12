/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_touch_suite - two-finger pinch zoom test.
 *
 * The card is rendered once per widget size into an opaque QPixmap and
 * then blitted with the current scale/pan.  Each frame only repaints the
 * union of the old and new card rectangles plus the touch points; the
 * status text is refreshed at ~10 Hz unless the card covers it.  This
 * follows the FB+GE2D guidelines: no per-frame checkerboard/path/text
 * rebuild, one scene-like blit instead.
 */

#ifndef AIC_ZOOMVIEW_H
#define AIC_ZOOMVIEW_H

#include "testview.h"

#include <QImage>

#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QVector>

class QMouseEvent;
class QTimer;
class QWheelEvent;

class ZoomView : public TestView
{
public:
    explicit ZoomView(QWidget *parent = nullptr);

    void reset() override;
    void clearActive() override;

protected:
    // The card is transparent away from its own rect, so this surface
    // paints the shared background itself instead of asking the base for
    // the two solid fills.
    bool paintsOwnBackground() const override { return true; }

    void handleTouch(QTouchEvent *event) override;
    void paintContent(QPainter &painter) override;

    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void syncPair(bool rebase);
    void zoomAround(const QPointF &anchor, qreal newScale);

    void ensureCard();
    void snapshotFrame();
    QRectF cardRect(qreal scale, const QPointF &pan) const;
    QRectF pointVisualRect(const QPointF &pos) const;
    QRectF hudRect() const;
    QRectF hintRect() const;
    int hintState() const;

    void requestRepaint();
    void flushPending();
    void fullUpdate();

    QHash<int, QPointF> m_points;
    QVector<int> m_order;
    int m_pairA = -1;
    int m_pairB = -1;
    bool m_pairActive = false;
    qreal m_prevDistance = 0.0;
    QPointF m_prevMid;
    qreal m_lastDistance = 0.0;

    qreal m_scale = 1.0;
    QPointF m_pan;
    int m_maxFingers = 0;
    int m_cancelCount = 0;

    bool m_mouseDragging = false;
    QPointF m_mouseLast;

    // Card rendered once per size.
    QPixmap m_card;
    int m_cardSide = 0;

    // Per-frame snapshot: paint only what the damage calculation used.
    bool m_frameValid = false;
    qreal m_frameScale = 1.0;
    QPointF m_framePan;
    QHash<int, QPointF> m_framePoints;
    qreal m_frameDistance = 0.0;

    QRectF m_lastCardRect;
    QHash<int, QPointF> m_lastFramePoints;
    int m_lastHintState = -1;
    qint64 m_lastHudMs = 0;

    QTimer *m_refreshTimer = nullptr;
    bool m_updatePending = false;
    QElapsedTimer m_clock;
};

#endif // AIC_ZOOMVIEW_H
