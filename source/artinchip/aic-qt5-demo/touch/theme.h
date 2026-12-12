/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared dark theme and painting helpers for the touch surfaces.
 *
 * Header-only on purpose: the helpers are free functions used by every
 * touch view, so there is nothing to compile or link separately.
 */

#ifndef AIC_THEME_H
#define AIC_THEME_H

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QLinearGradient>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QRectF>
#include <QString>

namespace Theme {

inline QColor bgTop()       { return QColor(22, 27, 38); }
inline QColor bgBottom()    { return QColor(11, 13, 18); }
inline QColor text()        { return QColor(232, 237, 247); }
inline QColor green()       { return QColor(56, 211, 159); }
inline QColor amber()       { return QColor(255, 176, 58); }
inline QColor red()         { return QColor(255, 96, 104); }
inline QColor cyan()        { return QColor(56, 205, 222); }

inline QFont font(int pixelSize, bool bold = false)
{
    QFont f = QApplication::font();
    f.setPixelSize(qMax(8, pixelSize));
    f.setBold(bold);
    return f;
}

inline qreal clamp(qreal value, qreal low, qreal high)
{
    return value < low ? low : (value > high ? high : value);
}

// Vertical gradient plus a faint grid; the grid makes drag distance and
// coordinates readable while testing.
inline void paint_background(QPainter &p, const QRect &rect)
{
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    g.setColorAt(0.0, bgTop());
    g.setColorAt(1.0, bgBottom());
    p.fillRect(rect, g);

    p.setPen(QPen(QColor(255, 255, 255, 8), 1));
    for (int x = 0; x < rect.width(); x += 80)
        p.drawLine(x, rect.top(), x, rect.bottom());
    for (int y = 0; y < rect.height(); y += 80)
        p.drawLine(rect.left(), y, rect.right(), y);
}

inline void draw_panel(QPainter &p, const QRectF &rect,
                      const QColor &fill = QColor(18, 23, 32, 220),
                      const QColor & /*outline*/ = QColor(255, 255, 255, 28),
                      qreal /*radius*/ = 10.0)
{
    // Plain solid fill: a GE2D hardware op.  drawRoundedRect() is a path
    // and therefore a CPU fallback on every HUD/status repaint.
    p.fillRect(rect, fill);
}


} // namespace Theme

#endif // AIC_THEME_H
