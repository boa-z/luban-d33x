/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "pathicon.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>

namespace {

QPen strokePen(QPainter &p, qreal width)
{
    QPen pen(p.brush().color());
    pen.setWidthF(width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    return pen;
}

void drawHome(QPainter &p)
{
    QPainterPath roof;
    roof.moveTo(3, 11);
    roof.lineTo(12, 3.5);
    roof.lineTo(21, 11);
    roof.lineTo(19, 11);
    roof.lineTo(19, 20);
    roof.lineTo(13.5, 20);
    roof.lineTo(13.5, 14);
    roof.lineTo(10.5, 14);
    roof.lineTo(10.5, 20);
    roof.lineTo(5, 20);
    roof.lineTo(5, 11);
    roof.closeSubpath();
    p.drawPath(roof);
}

void drawGraph(QPainter &p)
{
    p.drawRoundedRect(QRectF(4, 13, 4, 8), 1.2, 1.2);
    p.drawRoundedRect(QRectF(10, 8, 4, 13), 1.2, 1.2);
    p.drawRoundedRect(QRectF(16, 4, 4, 17), 1.2, 1.2);
}

void drawVideo(QPainter &p)
{
    // Outlined screen with a filled play triangle: the old solid glyph
    // hid the triangle because both shapes used the same colour.
    const QColor color = p.brush().color();
    QPen pen(color, 1.7);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(3.0, 4.5, 18.0, 15.0), 3.0, 3.0);

    QPolygonF tri;
    tri << QPointF(10.0, 8.5) << QPointF(16.0, 12.0) << QPointF(10.0, 15.5);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPolygon(tri);
}

void drawImage(QPainter &p)
{
    const QColor color = p.brush().color();
    p.drawRoundedRect(QRectF(3, 4.5, 18, 15), 2.5, 2.5);
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.6));
    QPolygonF hill;
    hill << QPointF(5.5, 17) << QPointF(10, 11.5)
         << QPointF(13, 14.5) << QPointF(15.5, 12)
         << QPointF(18.5, 17);
    p.drawPolyline(hill);
    p.drawEllipse(QPointF(16.5, 8.2), 1.6, 1.6);
    Q_UNUSED(color);
}

void drawTouch(QPainter &p)
{
    // The contact mark the finger surfaces themselves draw: a ring with
    // the reported point at its centre.  A hand glyph was tried first and
    // read as a thumbs-up at 24 px, which is the wrong signal entirely.
    p.setPen(Qt::NoPen);
    p.setBrush(p.brush().color());

    QPainterPath ring;
    ring.setFillRule(Qt::OddEvenFill);
    ring.addEllipse(QPointF(12.0, 12.0), 9.8, 9.8);
    ring.addEllipse(QPointF(12.0, 12.0), 6.8, 6.8);
    p.drawPath(ring);

    p.drawEllipse(QPointF(12.0, 12.0), 3.4, 3.4);
}

void drawChip(QPainter &p)
{
    p.drawRoundedRect(QRectF(6, 6, 12, 12), 2.5, 2.5);
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.5));
    p.drawRoundedRect(QRectF(9.5, 9.5, 5, 5), 1, 1);
    for (int i = 0; i < 3; i++) {
        const qreal v = 7 + i * 5;
        p.drawLine(QPointF(v, 6), QPointF(v, 3));
        p.drawLine(QPointF(v, 21), QPointF(v, 18));
        p.drawLine(QPointF(6, v), QPointF(3, v));
        p.drawLine(QPointF(21, v), QPointF(18, v));
    }
}

void drawSettings(QPainter &p)
{
    QPainterPath gear;
    for (int i = 0; i < 8; i++) {
        QTransform t;
        t.translate(12, 12);
        t.rotate(i * 45);
        QPainterPath tooth;
        tooth.addRoundedRect(QRectF(-1.4, -10.2, 2.8, 3.4), 1.1, 1.1);
        gear.addPath(t.map(tooth));
    }
    gear.addEllipse(QPointF(12, 12), 6.2, 6.2);
    QPainterPath hole;
    hole.addEllipse(QPointF(12, 12), 2.6, 2.6);
    p.drawPath(gear.subtracted(hole));
}

void drawWifi(QPainter &p)
{
    /* Three concentric arcs above the dot, the conventional WiFi glyph.
     * The bands are filled rather than stroked -- a 2 px antialiased
     * curve has no fully covered pixel at this size, which left the
     * glyph dimmer than the solid icons beside it -- and the band and
     * gap widths matter: at 2.3 / 3.5 the innermost band overlapped the
     * dot and the whole lower half fused into one blob, so the glyph
     * read as two bars instead of three. */
    p.setPen(Qt::NoPen);
    p.setBrush(p.brush().color());

    /* The fan is wide and short by nature, so it has to be sized by its
     * width to sit level with the square glyphs beside it: at the outer
     * radius below the 45-degree ends land on x = 3 and 21, the same
     * span the house and the chip use. */
    const QPointF apex(12.0, 17.6);
    const qreal band = 2.0;
    const qreal radii[] = { 12.7, 9.1, 5.5 };
    for (const qreal r : radii) {
        const QRectF outer(apex.x() - r, apex.y() - r, r * 2.0, r * 2.0);
        const qreal inner = r - band;
        const QRectF edge(apex.x() - inner, apex.y() - inner,
                          inner * 2.0, inner * 2.0);

        QPainterPath wedge;
        wedge.arcMoveTo(outer, 45.0);
        wedge.arcTo(outer, 45.0, 90.0);
        wedge.arcTo(edge, 135.0, -90.0);
        wedge.closeSubpath();
        p.drawPath(wedge);
    }

    p.drawEllipse(apex, 1.9, 1.9);
}

void drawNetwork(QPainter &p)
{
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.8));
    p.drawRoundedRect(QRectF(3.5, 8, 17, 11), 2, 2);
    p.drawLine(QPointF(8, 8), QPointF(8, 5));
    p.drawLine(QPointF(16, 8), QPointF(16, 5));
    p.drawLine(QPointF(8, 5), QPointF(16, 5));
    p.drawLine(QPointF(10, 12.5), QPointF(14, 12.5));
}

void drawThermometer(QPainter &p)
{
    p.drawRoundedRect(QRectF(9.5, 3, 5, 13), 2.5, 2.5);
    p.drawEllipse(QPointF(12, 18.5), 3.6, 3.6);
}

void drawRam(QPainter &p)
{
    p.drawRoundedRect(QRectF(3, 7, 18, 10), 2, 2);
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.4));
    for (int i = 0; i < 3; i++)
        p.drawLine(QPointF(8 + i * 4, 9.5), QPointF(8 + i * 4, 14.5));
}

void drawClock(QPainter &p)
{
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.8));
    p.drawEllipse(QPointF(12, 12), 8.4, 8.4);
    p.drawLine(QPointF(12, 12), QPointF(12, 7.4));
    p.drawLine(QPointF(12, 12), QPointF(15.6, 13.6));
}

void drawChevron(QPainter &p, bool left)
{
    QPolygonF poly;
    if (left)
        poly << QPointF(15, 5) << QPointF(9, 12) << QPointF(15, 19);
    else
        poly << QPointF(9, 5) << QPointF(15, 12) << QPointF(9, 19);
    QPainterPath path;
    path.addPolygon(poly);
    path.closeSubpath();
    p.drawPath(path);
}

void drawSun(QPainter &p)
{
    p.drawEllipse(QPointF(12, 12), 4.2, 4.2);
    p.save();
    p.translate(12, 12);
    for (int i = 0; i < 8; i++) {
        p.save();
        p.rotate(i * 45);
        p.drawRoundedRect(QRectF(-1, -10, 2, 3), 1, 1);
        p.restore();
    }
    p.restore();
}

void drawMoon(QPainter &p)
{
    QPainterPath outer;
    outer.addEllipse(QRectF(4, 2.5, 16, 19));
    QPainterPath inner;
    inner.addEllipse(QRectF(9, 0.5, 14, 17));
    p.drawPath(outer.subtracted(inner));
}

void drawBack(QPainter &p)
{
    QPolygonF arrow;
    arrow << QPointF(11, 5) << QPointF(4, 12) << QPointF(11, 19)
          << QPointF(11, 14.5) << QPointF(20, 14.5)
          << QPointF(20, 9.5) << QPointF(11, 9.5);
    p.drawPolygon(arrow);
}

void drawVolume(QPainter &p)
{
    QPolygonF speaker;
    speaker << QPointF(3.5, 9.5) << QPointF(7, 9.5)
            << QPointF(11.5, 5) << QPointF(11.5, 19)
            << QPointF(7, 14.5) << QPointF(3.5, 14.5);
    p.drawPolygon(speaker);
    p.setBrush(Qt::NoBrush);
    p.setPen(strokePen(p, 1.8));
    p.drawArc(QRectF(10, 7, 6, 10), -55 * 16, 110 * 16);
    p.drawArc(QRectF(12, 4.5, 9, 15), -50 * 16, 100 * 16);
}

void drawClose(QPainter &p)
{
    p.save();
    p.translate(12, 12);
    p.rotate(45);
    p.drawRoundedRect(QRectF(-8, -1.3, 16, 2.6), 1.3, 1.3);
    p.rotate(90);
    p.drawRoundedRect(QRectF(-8, -1.3, 16, 2.6), 1.3, 1.3);
    p.restore();
}

void drawCheck(QPainter &p)
{
    QPainterPath path;
    path.moveTo(4.5, 12.5);
    path.lineTo(9.5, 17.5);
    path.lineTo(19.5, 6.5);
    p.setPen(strokePen(p, 2.6));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void drawPlay(QPainter &p)
{
    QPolygonF tri;
    tri << QPointF(7, 4.5) << QPointF(19, 12) << QPointF(7, 19.5);
    p.drawPolygon(tri);
}

void drawPlayer(QPainter &p)
{
    // Play triangle knocked out of a disc: the media-player badge.  The
    // bare triangle the transport buttons use is too light to sit beside
    // the WiFi fan on a card -- its ink covers barely half the tile.
    p.setPen(Qt::NoPen);
    p.setBrush(p.brush().color());

    QPainterPath badge;
    badge.setFillRule(Qt::OddEvenFill);
    badge.addEllipse(QPointF(12.0, 12.0), 9.7, 9.7);

    // Optically centred: a triangle's mass sits left of its bounding box.
    QPolygonF tri;
    tri << QPointF(9.8, 7.5) << QPointF(16.8, 12.0) << QPointF(9.8, 16.5);
    badge.addPolygon(tri);
    p.drawPath(badge);
}

void drawPause(QPainter &p)
{
    p.drawRoundedRect(QRectF(6.5, 4.5, 4, 15), 1.3, 1.3);
    p.drawRoundedRect(QRectF(13.5, 4.5, 4, 15), 1.3, 1.3);
}

void drawReplay(QPainter &p)
{
    QPen pen = strokePen(p, 2.2);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(4.5, 4.5, 15, 15), 70 * 16, 280 * 16);

    p.setPen(Qt::NoPen);
    p.setBrush(pen.color());
    QPolygonF head;
    head << QPointF(15.4, 2.0) << QPointF(19.6, 6.6)
         << QPointF(13.2, 8.0);
    p.drawPolygon(head);
}

void drawSpark(QPainter &p)
{
    QPolygonF star;
    star << QPointF(12, 2) << QPointF(14.4, 9.6) << QPointF(22, 12)
         << QPointF(14.4, 14.4) << QPointF(12, 22) << QPointF(9.6, 14.4)
         << QPointF(2, 12) << QPointF(9.6, 9.6);
    p.drawPolygon(star);
}

void drawFullscreen(QPainter &p)
{
    const qreal t = 2.2;
    const qreal l = 3;
    p.drawRect(QRectF(l, l, 5, t));
    p.drawRect(QRectF(l, l, t, 5));
    p.drawRect(QRectF(21 - 5, l, 5, t));
    p.drawRect(QRectF(21 - t, l, t, 5));
    p.drawRect(QRectF(l, 21 - t, 5, t));
    p.drawRect(QRectF(l, 21 - 5, t, 5));
    p.drawRect(QRectF(21 - 5, 21 - t, 5, t));
    p.drawRect(QRectF(21 - t, 21 - 5, t, 5));
}

void paintIcon(QPainter &p, PathIcon::Icon icon)
{
    switch (icon) {
    case PathIcon::Home:       drawHome(p); break;
    case PathIcon::Graph:      drawGraph(p); break;
    case PathIcon::Video:      drawVideo(p); break;
    case PathIcon::Image:      drawImage(p); break;
    case PathIcon::Touch:      drawTouch(p); break;
    case PathIcon::Chip:
    case PathIcon::Cpu:        drawChip(p); break;
    case PathIcon::Settings:   drawSettings(p); break;
    case PathIcon::Play:       drawPlay(p); break;
    case PathIcon::Player:     drawPlayer(p); break;
    case PathIcon::Pause:      drawPause(p); break;
    case PathIcon::Replay:     drawReplay(p); break;
    case PathIcon::Clock:      drawClock(p); break;
    case PathIcon::Temp:       drawThermometer(p); break;
    case PathIcon::Ram:        drawRam(p); break;
    case PathIcon::Wifi:       drawWifi(p); break;
    case PathIcon::Network:    drawNetwork(p); break;
    case PathIcon::ChevronLeft:  drawChevron(p, true); break;
    case PathIcon::ChevronRight: drawChevron(p, false); break;
    case PathIcon::Sun:        drawSun(p); break;
    case PathIcon::Moon:       drawMoon(p); break;
    case PathIcon::Back:       drawBack(p); break;
    case PathIcon::Volume:     drawVolume(p); break;
    case PathIcon::Fullscreen: drawFullscreen(p); break;
    case PathIcon::Spark:      drawSpark(p); break;
    case PathIcon::Close:      drawClose(p); break;
    case PathIcon::Check:      drawCheck(p); break;
    default:                   drawSpark(p); break;
    }
}

QHash<QString, QPixmap> &iconCache()
{
    static QHash<QString, QPixmap> cache;
    return cache;
}

} // namespace

namespace PathIcon {

void draw(QPainter &painter, Icon icon, const QRectF &rect,
          const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(rect.topLeft());
    painter.scale(rect.width() / 24.0, rect.height() / 24.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    paintIcon(painter, icon);
    painter.restore();
}

QPixmap pixmap(Icon icon, int size, const QColor &color)
{
    const QString key = QStringLiteral("%1_%2_%3")
                            .arg(static_cast<int>(icon))
                            .arg(size)
                            .arg(color.rgba());
    QHash<QString, QPixmap> &cache = iconCache();
    const auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return it.value();

    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    draw(p, icon, QRectF(0, 0, size, size), color);
    p.end();
    cache.insert(key, pm);
    return pm;
}

} // namespace PathIcon
