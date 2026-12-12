/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "glasspanel.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include "theme/thememanager.h"
#include "theme/tokens.h"

GlassPanel::GlassPanel(const QString &title, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
{
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);

    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(20, 56, 20, 20);
    m_layout->setSpacing(12);
}

void GlassPanel::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.fillRect(rect(), p.bg1);

    const QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    QPainterPath path;
    path.addRoundedRect(r, Aic::Metrics::CardRadius, Aic::Metrics::CardRadius);
    painter.fillPath(path, p.card);
    QPen pen(p.border);
    pen.setWidthF(1.0);
    painter.strokePath(path, pen);

    QFont titleFont = font();
    titleFont.setPixelSize(18);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(p.text1);
    painter.drawText(QRectF(r.left() + 20, r.top() + 18, r.width() - 40, 24),
                     Qt::AlignLeft | Qt::AlignVCenter, m_title);
}
