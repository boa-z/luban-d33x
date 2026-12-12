/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "compositingpage.h"

#include <QLinearGradient>
#include <QPainter>
#include <QTimer>

// Height of the sliding band, in pixels.
static const int kBandHeight = 56;
// How far it moves per tick.
static const int kBandStep = 7;

CompositingPage::CompositingPage(QWidget *parent)
    : QWidget(parent)
{
    // No background: the page is the transparent one.
    setAutoFillBackground(false);

    m_timer = new QTimer(this);
    m_timer->setInterval(60);
    connect(m_timer, &QTimer::timeout, this, &CompositingPage::tick);
}

void CompositingPage::setActive(bool active)
{
    if (active) {
        m_band = -kBandHeight;
        if (m_bandOn)
            m_timer->start();
        update();
    } else {
        m_timer->stop();
    }
}

void CompositingPage::setBandEnabled(bool on)
{
    m_bandOn = on;
    m_timer->stop();
    m_band = -kBandHeight;
    update();
}

void CompositingPage::tick()
{
    // Only the two strips the band left and entered are repainted, which
    // is also the cheapest way to keep checking that a partial repaint
    // composites the same way a full one does.
    const QRect old(0, m_band, width(), kBandHeight);
    m_band += kBandStep;
    if (m_band > height())
        m_band = -kBandHeight;
    update(old.united(QRect(0, m_band, width(), kBandHeight)));
}

void CompositingPage::paintEvent(QPaintEvent *)
{
    QPainter p(this);

    // Nothing fills this page's background for it -- the window is
    // translucent, so Qt skips its own background fill -- which makes
    // this the first thing every frame has to do: punch the page out
    // with a Source fill of a transparent color. Source is the one mode
    // that replaces the destination instead of blending with it, so the
    // pixels come out fully transparent, and it is also what keeps a
    // page switch from leaving the previous page behind.
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);

    const int w = width();
    const int h = height();
    const int margin = 20;

    QFont f = font();
    f.setPointSize(13);
    p.setFont(f);
    p.setPen(QColor(255, 255, 255, 200));
    p.drawText(QRect(margin, 12, w - 2 * margin, 24),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("UI alpha over the layer below "
                              "(translucent window; nothing behind reads black)"));

    const int gap = 16;
    const int probeW = (w - 2 * margin - 3 * gap) / 4;
    const int probeH = probeW * 2 / 3;
    const int probeY = 48;

    auto probeRect = [&](int i) {
        return QRect(margin + i * (probeW + gap), probeY, probeW, probeH);
    };

    // 1. Opaque: the layer below is hidden completely.
    p.fillRect(probeRect(0), QColor(0, 64, 200));

    // 2. Half transparent black: the layer below shows through at half
    //    brightness, so it reads as a dimmed version of the video.
    p.fillRect(probeRect(1), QColor(0, 0, 0, 128));

    // 3. Half transparent red. Straight alpha composites this as
    //    red/2 + below/2 -- half red mixed with the video. A value that
    //    is premultiplied where straight is expected (or the other way
    //    round) collapses it towards pure red instead.
    p.fillRect(probeRect(2), QColor(255, 0, 0, 128));

    // 4. Per-pixel alpha: an opaque-to-transparent ramp, so the video
    //    fades in across the probe instead of cutting in.
    QLinearGradient ramp(0, probeY, 0, probeY + probeH);
    ramp.setColorAt(0.0, QColor(0, 200, 0, 255));
    ramp.setColorAt(1.0, QColor(0, 200, 0, 0));
    p.fillRect(probeRect(3), ramp);

    // Expected result of each probe, under it.
    static const char *kLabels[4] = {
        "opaque 255", "black 128", "red 128", "alpha 255->0",
    };
    static const char *kExpects[4] = {
        "hides the video", "video at half", "half red, half video",
        "video fades in",
    };
    f.setPointSize(11);
    p.setFont(f);
    for (int i = 0; i < 4; i++) {
        const QRect r = probeRect(i);
        p.setPen(QColor(255, 255, 255, 220));
        p.drawText(QRect(r.x(), r.bottom() + 6, r.width(), 20),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QLatin1String(kLabels[i]));
        p.setPen(QColor(255, 255, 255, 140));
        p.drawText(QRect(r.x(), r.bottom() + 26, r.width(), 20),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QLatin1String(kExpects[i]));
    }

    // Antialiased text straight onto the layer below: every edge pixel
    // is partial alpha, so a wrong alpha convention shows up as dark or
    // bright fringes around the glyphs. The same string once more, fully
    // opaque, right under it: whatever the two do not do together is
    // about the transparency, whatever they do together is about the
    // rendering underneath both.
    f.setPointSize(30);
    f.setBold(true);
    p.setFont(f);
    const int textTop = probeY + probeH + 42;
    p.setPen(QColor(255, 255, 0, 190));
    p.drawText(QRect(margin, textTop, w - 2 * margin, 44),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("alpha 190 over the layer below"));
    p.setPen(QColor(255, 255, 0));
    p.drawText(QRect(margin, textTop + 44, w - 2 * margin, 44),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("alpha 255, same string"));

    // The band slides over everything, so a moving element composites
    // the same way a still one does -- and it is the only thing here
    // that repaints partially.
    if (m_bandOn)
        p.fillRect(QRect(0, m_band, w, kBandHeight),
                   QColor(255, 255, 255, 90));
}
