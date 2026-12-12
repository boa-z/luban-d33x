/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef COMPOSITINGPAGE_H
#define COMPOSITINGPAGE_H

#include <QWidget>

class QTimer;

// Page 2: what this layer's alpha does to whatever is below it.
//
// The window is translucent (see TestWindow) and this page deliberately
// has no background of its own, so every pixel it leaves unpainted keeps
// its alpha and shows the layer underneath -- a playing video, when one
// is running. Each probe answers one question about the alpha the layer
// composites with, so a look at the screen is enough to tell whether the
// hardware path and the CPU raster path agree.
class CompositingPage : public QWidget
{
    Q_OBJECT
public:
    explicit CompositingPage(QWidget *parent = nullptr);

    // The sliding band is the page's only animation; it runs while the
    // page is on screen, like the cube's rotation.
    void setActive(bool active);

    // The band is also the page's only moving element, so freezing it
    // tells apart what changes on its own from what the band drags
    // along: with it off the page repaints once and then stays put.
    void setBandEnabled(bool on);

protected:
    void paintEvent(QPaintEvent *ev) override;

private slots:
    void tick();

private:
    QTimer *m_timer;
    int m_band = 0;
    bool m_bandOn = true;
};

#endif // COMPOSITINGPAGE_H
