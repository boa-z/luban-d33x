/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "testview.h"

#include "theme.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QEvent>
#include <QFontMetrics>
#include <QHideEvent>
#include <QPainter>
#include <QTouchEvent>

TestView::TestView(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
}

bool TestView::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        handleTouch(static_cast<QTouchEvent *>(event));
        event->accept();
        return true;
    default:
        break;
    }
    return QWidget::event(event);
}

void TestView::paintEvent(QPaintEvent *event)
{
    m_paintRegion = event->rect();
    const bool logSlowPaint =
            !qEnvironmentVariableIsEmpty("AIC_TOUCH_PAINT_LOG");
    QElapsedTimer paintTimer;
    if (logSlowPaint)
        paintTimer.start();

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    if (!paintsOwnBackground()) {
        // On aicdisplay/GE2D a solid brush fill goes through the hardware
        // rect-fill path.  Gradients, 1 px grid lines and ARGB QPixmap
        // blits all fall back to CPU raster, so keep the background to
        // two solid fills here.
        const QColor base(11, 13, 18);
        const QColor topBandColor(22, 27, 38);
        painter.fillRect(event->rect(), base);

        const QRect topBand(0, 0, width(), qMax(1, height() * 28 / 100));
        const QRect bandDirty = event->rect() & topBand;
        if (!bandDirty.isEmpty())
            painter.fillRect(bandDirty, topBandColor);
    }

    paintContent(painter);

    if (logSlowPaint) {
        const qint64 ms = paintTimer.elapsed();
        if (ms >= 25) {
            const QRect r = event->rect();
            qInfo("aic-qt5-demo: slow paint %lld ms region=(%d,%d %dx%d)",
                  ms, r.x(), r.y(), r.width(), r.height());
        }
    }
}

void TestView::hideEvent(QHideEvent *event)
{
    clearActive();
    QWidget::hideEvent(event);
}

void TestView::drawHud(QPainter &painter, const QStringList &lines,
                       const QPointF &topLeft) const
{
    if (lines.isEmpty())
        return;

    const QFont f = Theme::font(15);
    const QFontMetrics metrics(f);
    painter.setFont(f);

    int textWidth = 0;
    for (const QString &line : lines)
        textWidth = qMax(textWidth, metrics.width(line));

    const int lineHeight = metrics.lineSpacing() + 2;
    const int padX = 12;
    const int padY = 9;
    const QRectF box(topLeft,
                     QSizeF(textWidth + 2 * padX,
                            lines.size() * lineHeight + 2 * padY));
    Theme::draw_panel(painter, box, QColor(15, 19, 27, 220),
                     QColor(255, 255, 255, 30));

    // One drawText for the whole block: every drawText call is a CPU
    // fallback on GE2D, so per-line calls multiply the cost.
    painter.setPen(Theme::text());
    painter.drawText(QRectF(box.left() + padX, box.top() + padY,
                            textWidth, lines.size() * lineHeight),
                     Qt::AlignLeft | Qt::AlignTop,
                     lines.join(QLatin1Char('\n')));
}

void TestView::drawBottomHint(QPainter &painter, const QString &text,
                              const QColor &color) const
{
    const QFont f = Theme::font(16);
    const QFontMetrics metrics(f);
    painter.setFont(f);

    const int padX = 16;
    const int padY = 8;
    const int w = metrics.width(text) + 2 * padX;
    const int h = metrics.height() + 2 * padY;
    const QRectF box((width() - w) / 2.0, height() - h - 14.0, w, h);

    if (paintsHintPanel())
        Theme::draw_panel(painter, box, QColor(15, 19, 27, 210),
                         QColor(255, 255, 255, 24));
    painter.setPen(color);
    painter.drawText(box, Qt::AlignCenter, text);
}
