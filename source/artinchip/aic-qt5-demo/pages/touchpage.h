/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_TOUCHPAGE_H
#define AIC_TOUCHPAGE_H

#include <QElapsedTimer>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "pagebase.h"

class CubeView;
class MultiPointerView;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTouchEvent;
class SinglePointerView;
class SlideView;
class ZoomView;

/* Touch test bench: the aic_touch_suite surfaces hosted beside an
 * ArtVG-style control panel.  The panel owns the mode buttons so that
 * each surface keeps the whole viewport to itself, which is what the
 * suite's "leaf surfaces own the touch stream" design expects. */
class TouchPage : public PageBase
{
    Q_OBJECT

public:
    explicit TouchPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;
    void onLeave() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setSurface(int index);
    void resetSurface();
    void clearReadout();
    void applyMask(QWidget *surface);
    bool isSurface(const QObject *object) const;
    void noteTouchEvent(QTouchEvent *event);
    void updateRate();

    QStackedWidget *m_stack = nullptr;
    SinglePointerView *m_single = nullptr;
    MultiPointerView *m_multi = nullptr;
    SlideView *m_slide = nullptr;
    ZoomView *m_zoom = nullptr;
    CubeView *m_cube = nullptr;

    QLabel *m_contacts = nullptr;
    QLabel *m_rate = nullptr;
    QLabel *m_description = nullptr;
    QVector<QPushButton *> m_buttons;

    /* Touch events counted since the last rate tick. */
    QTimer m_rateTimer;
    QElapsedTimer m_clock;
    int m_events = 0;
    bool m_cubeLoaded = false;
};

#endif // AIC_TOUCHPAGE_H
