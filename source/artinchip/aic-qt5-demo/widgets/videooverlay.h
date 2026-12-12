/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Overlay controls shared by the video page and the wireless stream page:
 * a translucent control plate, a gradient play button and a round
 * icon/text button.
 */

#ifndef AIC_VIDEOOVERLAY_H
#define AIC_VIDEOOVERLAY_H

#include <QLinearGradient>
#include <QPainter>
#include <QPushButton>

#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/pathicon.h"

/* Formats a transport position as mm:ss. */
inline QString format_play_time(qint64 ms)
{
    const qint64 secs = qMax<qint64>(0, ms) / 1000;

    return QStringLiteral("%1:%2")
        .arg(secs / 60, 2, 10, QLatin1Char('0'))
        .arg(secs % 60, 2, 10, QLatin1Char('0'));
}

/* Big centred readout shown while the volume keys are pressed, like a
 * TV OSD. */
inline void draw_volume_osd(QPainter &painter, const QRect &area, int volume)
{
    QFont font = painter.font();
    font.setPixelSize(56);
    font.setWeight(QFont::Bold);
    painter.setFont(font);
    QColor ink = ThemeManager::instance().palette().warning;
    ink.setAlpha(235);
    painter.setPen(ink);
    painter.drawText(area, Qt::AlignCenter,
                     QStringLiteral("Volume: %1").arg(volume));
}

/* Clears the video rectangle out of the UI layer so the mpp_disp layer
 * below it becomes visible, and outlines it. */
inline void paint_layer_hole(QPainter &painter, const QRectF &area,
                           const QColor &border)
{
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(area, Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

    QPen pen(border);
    pen.setWidthF(1.0);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area);
}

class OverlayButton : public QPushButton
{
public:
    OverlayButton(const QString &text, int size, QWidget *parent = nullptr)
        : QPushButton(text, parent)
        , m_size(size)
    {
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(size, size);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }

    void setGlyph(PathIcon::Icon icon)
    {
        m_icon = icon;
        m_hasIcon = true;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const Aic::Palette &p = ThemeManager::instance().palette();

        const QRectF circle = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QColor fill = p.card;
        fill.setAlpha(100);
        QColor border = p.border;
        border.setAlpha(55);
        QColor fg = p.text1;

        if (isDown()) {
            fill = p.accent;
            fill.setAlpha(120);
            border = p.accent;
            fg = p.ink;
        } else if (underMouse()) {
            fill = p.cardHover;
            fill.setAlpha(120);
            border = p.border;
            border.setAlpha(100);
        }

        painter.setPen(QPen(border, 1.0));
        painter.setBrush(fill);
        painter.drawEllipse(circle);

        if (m_hasIcon) {
            const int iconSize = m_size / 2;
            painter.drawPixmap(
                QPointF(circle.center().x() - iconSize / 2.0,
                        circle.center().y() - iconSize / 2.0),
                PathIcon::pixmap(m_icon, iconSize, fg));
        } else {
            QFont f = font();
            f.setPixelSize(qMax(14, m_size / 2));
            f.setWeight(QFont::DemiBold);
            painter.setFont(f);
            painter.setPen(fg);
            painter.drawText(rect(), Qt::AlignCenter, QPushButton::text());
        }
    }

private:
    int m_size;
    PathIcon::Icon m_icon = PathIcon::Back;
    bool m_hasIcon = false;
};

/*
 * Round play/pause key with an accent gradient body. The playing state is
 * carried by the "playing" dynamic property so the page can keep a plain
 * QPushButton pointer.
 */
class PlayButton : public QPushButton
{
public:
    explicit PlayButton(int size = 48, QWidget *parent = nullptr)
        : QPushButton(parent)
        , m_size(size)
    {
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(size, size);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }

    void setPlaying(bool playing)
    {
        setProperty("playing", playing);
        update();
    }

    bool isPlaying() const { return property("playing").toBool(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF circle = QRectF(rect()).adjusted(1, 1, -1, -1);
        const Aic::Palette &p = ThemeManager::instance().palette();
        QLinearGradient fill(circle.topLeft(), circle.bottomRight());
        QColor accent0 = p.accent;
        QColor accent1 = p.accent2;
        // Softer body: the full-strength accent reads as a solid blob next
        // to the translucent controls around it.
        accent0.setAlpha(125);
        accent1.setAlpha(125);
        fill.setColorAt(0.0, accent0);
        fill.setColorAt(1.0, accent1);

        painter.setPen(Qt::NoPen);
        painter.setBrush(isEnabled() ? QBrush(fill) : QBrush(p.text3));
        painter.drawEllipse(circle);

        const int iconSize = qMax(16, m_size / 2);
        painter.drawPixmap(
            QPointF(circle.center().x() - iconSize / 2.0,
                    circle.center().y() - iconSize / 2.0),
            PathIcon::pixmap(property("playing").toBool() ? PathIcon::Pause
                                                          : PathIcon::Play,
                             iconSize, p.ink));
    }

private:
    int m_size;
};

/*
 * Frameless strip that only hosts the click target and the text/slider
 * widgets; the page paints the play button itself.
 */
class ControlBar : public QWidget
{
public:
    explicit ControlBar(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAutoFillBackground(false);
    }

    /* Pages that want the controls to float directly over the video can
     * drop the translucent plate. */
    void setPlateVisible(bool visible)
    {
        if (m_plateVisible == visible)
            return;

        m_plateVisible = visible;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!m_plateVisible)
            return;

        // A translucent plate keeps the time label and scrubber legible
        // over bright video frames. Rounded paths do not reach the screen
        // on this paint engine, so the ends are drawn as ellipses.
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(8, 14, 26, 80));

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = r.height() / 2.0;
        painter.drawRect(QRectF(r.left() + radius, r.top(),
                                qMax<qreal>(0.0, r.width() - 2 * radius),
                                r.height()));
        painter.drawEllipse(QRectF(r.left(), r.top(),
                                   r.height(), r.height()));
        painter.drawEllipse(QRectF(r.right() - r.height(), r.top(),
                                   r.height(), r.height()));
    }

private:
    bool m_plateVisible = true;
};


#endif // AIC_VIDEOOVERLAY_H
