/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "statpill.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>

#include "theme/thememanager.h"
#include "theme/tokens.h"

StatPill::StatPill(PathIcon::Icon icon, const QString &label,
                   const QColor &accent, QWidget *parent)
    : QWidget(parent)
    , m_icon(icon)
    , m_label(label)
    , m_value(QStringLiteral("--"))
    , m_accent(accent)
{
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMinimumHeight(56);
}

void StatPill::setValue(const QString &value)
{
    if (m_value == value)
        return;

    m_value = value;
    update();
}

void StatPill::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.fillRect(rect(), p.bg1);

    QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    QPainterPath path;
    path.addRoundedRect(r, 14, 14);
    painter.fillPath(path, p.card);
    QPen pen(p.border);
    pen.setWidthF(1.0);
    painter.strokePath(path, pen);

    const QPixmap icon = PathIcon::pixmap(m_icon, 22, m_accent);
    painter.drawPixmap(QPointF(r.left() + 16, r.center().y() - 11), icon);

    QFont valueFont = font();
    valueFont.setPixelSize(19);
    valueFont.setWeight(QFont::DemiBold);
    painter.setFont(valueFont);
    painter.setPen(p.text1);
    painter.drawText(QRectF(r.left() + 48, r.top() + 8, r.width() - 62, 24),
                     Qt::AlignLeft | Qt::AlignVCenter, m_value);

    QFont labelFont = font();
    labelFont.setPixelSize(11);
    painter.setFont(labelFont);
    painter.setPen(p.text3);
    painter.drawText(QRectF(r.left() + 48, r.top() + 30, r.width() - 62, 16),
                     Qt::AlignLeft | Qt::AlignVCenter, m_label);
}
