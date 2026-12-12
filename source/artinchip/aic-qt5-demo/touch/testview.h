/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_touch_suite - base class for the touch test surfaces.
 *
 * Only leaf test surfaces accept touch events.  Keeping the filter
 * buttons and tab bar outside these widgets lets Qt synthesize mouse
 * events for them, which is what QPushButton/QTabBar need on the board.
 */

#ifndef AIC_TESTVIEW_H
#define AIC_TESTVIEW_H

#include <QColor>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QWidget>

class QPainter;
class QTouchEvent;

class TestView : public QWidget
{
public:
    explicit TestView(QWidget *parent = nullptr);

    // Forget live touches and statistics, keep the page usable.
    virtual void reset() {}
    // Drop live touch ids but keep the statistics (used when hidden).
    virtual void clearActive() {}

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    virtual void handleTouch(QTouchEvent *event) { Q_UNUSED(event) }
    virtual void paintContent(QPainter &painter) { Q_UNUSED(painter) }

    // True when paintContent() draws an opaque scene covering the whole
    // dirty region itself; skips the default solid background fills.
    virtual bool paintsOwnBackground() const { return false; }

    // False when the surface wants the bottom hint text bare.  The two
    // trail surfaces are covered in colour, and a dark slab under the
    // amber line reads as a smudge rather than as a hint.
    virtual bool paintsHintPanel() const { return true; }

    void drawHud(QPainter &painter, const QStringList &lines,
                 const QPointF &topLeft = QPointF(14, 14)) const;
    void drawBottomHint(QPainter &painter, const QString &text,
                        const QColor &color = QColor(232, 237, 247)) const;


    // Current paint event region (widget coordinates). Unlike
    // QPainter::clipBoundingRect(), which is empty on this custom paint
    // engine, this is the real dirty region and can be used to skip
    // work outside the repaint.
    QRect paintRegion() const { return m_paintRegion; }

private:
    QRect m_paintRegion;
};

#endif // AIC_TESTVIEW_H
