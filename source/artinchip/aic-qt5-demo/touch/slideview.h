/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Vertical list scrolling test.
 *
 * The list is driven by QScroller's touch gesture, the normal Qt widget
 * scrolling route, and the status line counts the states that recognizer
 * goes through.
 */

#ifndef AIC_SLIDEVIEW_H
#define AIC_SLIDEVIEW_H

#include <QWidget>

class QLabel;
class QListWidget;

class SlideView : public QWidget
{
public:
    explicit SlideView(QWidget *parent = nullptr);

    void reset();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void updateStatus();

    QListWidget *m_list = nullptr;
    QLabel *m_status = nullptr;

    int m_beginCount = 0;
    int m_updateCount = 0;
    int m_endCount = 0;
    int m_cancelCount = 0;
    int m_wheelCount = 0;

    int m_lastValue = 0;
    int m_maxStep = 0;
    int m_maxReached = 0;
};

#endif // AIC_SLIDEVIEW_H
