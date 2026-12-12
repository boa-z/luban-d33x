/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Vector icon set drawn with QPainter paths. Each icon is rendered once
 * into a QPixmap and then blitted, so the ArtVG paint engine accelerates
 * the common case while strokes only cost during the initial render.
 */

#ifndef AIC_PATHICON_H
#define AIC_PATHICON_H

#include <QColor>
#include <QPixmap>

namespace PathIcon {

enum Icon {
    Home,
    Graph,
    Video,
    Image,
    Touch,
    Chip,
    Settings,
    Play,
    Player,
    Pause,
    Replay,
    Clock,
    Cpu,
    Temp,
    Ram,
    Wifi,
    Network,
    ChevronLeft,
    ChevronRight,
    Sun,
    Moon,
    Back,
    Volume,
    Fullscreen,
    Spark,
    Close,
    Check,
};

QPixmap pixmap(Icon icon, int size, const QColor &color);
void draw(QPainter &painter, Icon icon, const QRectF &rect,
          const QColor &color);

} // namespace PathIcon

#endif // AIC_PATHICON_H
