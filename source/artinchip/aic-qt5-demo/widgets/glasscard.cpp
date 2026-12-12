/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "glasscard.h"

#include <QFont>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "theme/thememanager.h"
#include "theme/tokens.h"

GlassCard::GlassCard(PathIcon::Icon icon, const QString &title,
                     const QString &subtitle, const QColor &accent,
                     QWidget *parent)
    : QWidget(parent)
    , m_icon(icon)
    , m_title(title)
    , m_subtitle(subtitle)
    , m_accent(accent)
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMinimumHeight(120);
}

void GlassCard::setBadge(const QString &badge)
{
    m_badge = badge;
    update();
}

void GlassCard::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Opaque base so the rounded corners do not punch through the page
    // when this widget repaints on its own.
    painter.fillRect(rect(), p.bg1);

    const qreal radius = Aic::Metrics::CardRadius;
    QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    QPainterPath path;
    path.addRoundedRect(r, radius, radius);

    QColor bg = m_pressed ? p.cardHover : (m_hover ? p.cardHover : p.card);
    if (m_pressed) {
        bg.setAlpha(qMin(255, bg.alpha() + 12));
    }
    painter.fillPath(path, bg);

    QPen borderPen(m_hover || m_pressed ? m_accent : p.border);
    borderPen.setWidthF(m_hover || m_pressed ? 1.4 : 1.0);
    painter.strokePath(path, borderPen);

    // Accent wash behind the icon. A linear gradient keeps this on the
    // ArtVG path; radial gradients would fall back to the CPU.
    const QRectF iconBg(r.left() + 20, r.top() + 20, 48, 48);
    QLinearGradient glow(iconBg.topLeft(), iconBg.bottomRight());
    QColor accentTop = m_accent;
    accentTop.setAlpha(70);
    QColor accentBottom = m_accent;
    accentBottom.setAlpha(18);
    glow.setColorAt(0.0, accentTop);
    glow.setColorAt(1.0, accentBottom);
    QPainterPath iconPath;
    iconPath.addRoundedRect(iconBg, 14, 14);
    painter.fillPath(iconPath, glow);

    const QPixmap icon = PathIcon::pixmap(m_icon, 26, m_accent);
    painter.drawPixmap(QPointF(iconBg.center().x() - 13,
                               iconBg.center().y() - 13), icon);

    QFont titleFont = font();
    titleFont.setPixelSize(20);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(p.text1);
    const QRectF titleRect(r.left() + 20, iconBg.bottom() + 14,
                           r.width() - 40, 26);
    painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter, m_title);

    QFont subFont = font();
    subFont.setPixelSize(13);
    subFont.setWeight(QFont::Normal);
    painter.setFont(subFont);
    painter.setPen(p.text2);
    const QRectF subRect(r.left() + 20, titleRect.bottom() + 4,
                         r.width() - 40, 36);
    painter.drawText(subRect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                     m_subtitle);

    if (!m_badge.isEmpty()) {
        QFont badgeFont = font();
        badgeFont.setPixelSize(11);
        badgeFont.setWeight(QFont::DemiBold);
        painter.setFont(badgeFont);
        const QFontMetrics fm(badgeFont);
        const int bw = fm.width(m_badge) + 16;
        const QRectF badgeRect(r.right() - bw - 14, r.top() + 16, bw, 22);
        QPainterPath badgePath;
        badgePath.addRoundedRect(badgeRect, 11, 11);
        painter.fillPath(badgePath, m_accent);
        painter.setPen(p.ink);
        painter.drawText(badgeRect, Qt::AlignCenter, m_badge);
    }

    // A quiet arrow in the bottom-right corner.
    const QPixmap arrow = PathIcon::pixmap(PathIcon::ChevronRight, 16,
                                           m_hover || m_pressed
                                               ? m_accent : p.text3);
    painter.drawPixmap(QPointF(r.right() - 28, r.bottom() - 28), arrow);
}

void GlassCard::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        update();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void GlassCard::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const bool inside = rect().contains(event->pos());
        m_pressed = false;
        update();
        if (inside)
            emit clicked();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void GlassCard::enterEvent(QEvent *event)
{
    m_hover = true;
    update();
    QWidget::enterEvent(event);
}

void GlassCard::leaveEvent(QEvent *event)
{
    m_hover = false;
    m_pressed = false;
    update();
    QWidget::leaveEvent(event);
}
