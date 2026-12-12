/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "pagebase.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include "theme/thememanager.h"
#include "theme/tokens.h"

PageBase::PageBase(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);

    // A translucent top-level clears a dirty region before repainting it;
    // the page must repaint its own background whenever a child update
    // would otherwise leave that region transparent.
    //
    // The page also wears the theme's stylesheet itself rather than being
    // handed one from the window: setStyleSheet() re-polishes the whole
    // subtree (~650 ms across the demo on this SoC), so only the page that
    // is on screen pays for it, and the rest take theirs in showEvent().
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this]() {
                if (isVisible())
                    setStyleSheet(ThemeManager::instance().styleSheet());
                else
                    m_styleStale = true;
                update();
            });
}

void PageBase::showEvent(QShowEvent *event)
{
    // Empty means it was built before any theme was applied.
    if (m_styleStale || styleSheet().isEmpty()) {
        setStyleSheet(ThemeManager::instance().styleSheet());
        m_styleStale = false;
    }

    QWidget::showEvent(event);
}

void PageBase::paintBackground(QPainter &painter)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    QLinearGradient bg(0, 0, width(), height());
    bg.setColorAt(0.0, p.bg0);
    bg.setColorAt(0.55, p.bg1);
    bg.setColorAt(1.0, p.bg2);
    painter.fillRect(rect(), bg);

    painter.setPen(Qt::NoPen);

    const bool dark = ThemeManager::instance().isDark();

    QColor halo = p.accent;
    halo.setAlpha(dark ? 16 : 22);
    painter.setBrush(halo);
    painter.drawEllipse(QPointF(width() * 0.86, height() * 0.08), 230, 230);

    QColor halo2 = p.accent2;
    halo2.setAlpha(dark ? 14 : 18);
    painter.setBrush(halo2);
    painter.drawEllipse(QPointF(width() * 0.08, height() * 0.96), 190, 190);
}

void PageBase::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    paintBackground(painter);
}
