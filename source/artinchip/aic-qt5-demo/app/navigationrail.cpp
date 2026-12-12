/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "navigationrail.h"

#include <QDir>
#include <QFont>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "app/pagetypes.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"

namespace {

/* Optical size of the brand mark.  Bare on the rail it can run wider than
 * the 30 px glyph that used to sit inside the tile. */
constexpr int kBrandWidth = 40;

/* Same lookup the pages use: AIC_QT5_DEMO_DIR when the demo runs out of
 * a checkout, /usr/local/aic-qt5-demo otherwise. */
QString brandLogoPath()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    const QString media = env.isEmpty()
        ? QStringLiteral("/usr/local/aic-qt5-demo/media")
        : QString::fromLocal8Bit(env) + QStringLiteral("/media");
    return media + QStringLiteral("/aic-logo.png");
}

struct Item {
    PathIcon::Icon icon;
    const char *label;
    int page;
};

/* Rail order.  Each item names the PageId it opens, so the rail no longer
 * has to stay in step with the PageId numbering.  The settings page is
 * deliberately absent: the home page card opens it. */
const Item kItems[NavigationRail::ItemCount] = {
    { PathIcon::Home,  "首页", PageHome },
    { PathIcon::Graph, "图形", PageArtVg },
    { PathIcon::Video, "影音", PageVideo },
    { PathIcon::Image, "图库", PageGallery },
    { PathIcon::Touch, "触摸", PageTouch },
    { PathIcon::Wifi,  "WiFi", PageWifi },
    { PathIcon::Chip,  "系统", PageSystem },
};

constexpr int kItemTop = 80;
/* Seven items have to fit under the brand mark in 600 px: 80 + 7 * 74
 * leaves the last box ending at 590.  The icon and label sizes below are
 * what that height buys, so they move together. */
constexpr int kItemHeight = 74;
constexpr int kIconSize = 28;
constexpr int kLabelSize = 13;

} // namespace

NavigationRail::NavigationRail(QWidget *parent)
    : QWidget(parent)
{
    setFixedWidth(Aic::Metrics::NavWidth);
    setMouseTracking(true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);

    /* Scaled once here rather than per paint: the rail repaints on every
     * hover, and a smooth scale of a 256 px logo is not free. */
    const QPixmap raw(brandLogoPath());
    if (!raw.isNull()) {
        m_brand = raw.scaledToWidth(kBrandWidth, Qt::SmoothTransformation);
    }

}

QRect NavigationRail::itemRect(int index) const
{
    return QRect(8, kItemTop + index * kItemHeight,
                 width() - 16, kItemHeight - 8);
}

int NavigationRail::indexAt(const QPoint &pos) const
{
    for (int i = 0; i < ItemCount; i++) {
        if (itemRect(i).contains(pos))
            return i;
    }

    return -1;
}

int NavigationRail::indexOfPage(int pageId)
{
    for (int i = 0; i < ItemCount; i++) {
        if (kItems[i].page == pageId)
            return i;
    }

    return -1;
}

void NavigationRail::setActive(int pageId)
{
    const int index = indexOfPage(pageId);
    if (m_active == index)
        return;

    m_active = index;
    update();
}

void NavigationRail::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient bg(0, 0, 0, height());
    bg.setColorAt(0.0, p.bg2);
    bg.setColorAt(1.0, p.bg1);
    painter.fillRect(rect(), bg);

    QPen border(p.border);
    border.setWidthF(1.0);
    painter.setPen(border);
    painter.drawLine(QPointF(width() - 0.5, 0), QPointF(width() - 0.5, height()));

    // Brand mark: a gradient tile with the SoC icon.
    const QRectF logo(20, 18, 48, 48);
    QLinearGradient logoBg(logo.topLeft(), logo.bottomRight());
    logoBg.setColorAt(0.0, p.accent);
    logoBg.setColorAt(1.0, p.accent2);
    QPainterPath logoPath;
    logoPath.addRoundedRect(logo, 15, 15);
    /* The real mark stands on its own: the tile was there to give the drawn
     * glyph something to sit on, and the logo brings its own weight.  The
     * tile stays as the fallback so a missing asset still looks deliberate. */
    if (m_brand.isNull()) {
        painter.fillPath(logoPath, logoBg);
        painter.drawPixmap(QPointF(logo.center().x() - 15,
                                   logo.center().y() - 15),
                           PathIcon::pixmap(PathIcon::Chip, 30, p.ink));
    } else {
        painter.drawPixmap(QPointF(logo.center().x() - m_brand.width() / 2.0,
                                   logo.center().y() - m_brand.height() / 2.0),
                           m_brand);
    }

    for (int i = 0; i < ItemCount; i++) {
        const QRect r = itemRect(i);
        const bool active = (i == m_active);
        const bool hover = (i == m_hover);

        if (active || hover) {
            QColor fill = active ? p.accent : p.cardHover;
            if (active)
                fill.setAlpha(34);

            /* A rounded path only rasterizes on this engine when its brush
             * is a gradient -- with a solid brush it lands as a band along
             * the top edge, which is what the stray grey bar was.  Two
             * identical stops keep the fill flat. */
            QLinearGradient block(QPointF(r.left(), r.top()),
                                  QPointF(r.left(), r.bottom()));
            block.setColorAt(0.0, fill);
            block.setColorAt(1.0, fill);
            QPainterPath itemPath;
            itemPath.addRoundedRect(QRectF(r), 15, 15);
            painter.fillPath(itemPath, block);
        }

        if (active) {
            QPainterPath bar;
            bar.addRoundedRect(QRectF(2, r.center().y() - 16, 3, 32), 1.5, 1.5);
            painter.fillPath(bar, p.accent);
        }

        const QColor iconColor = active ? p.accent : p.text3;
        const QPixmap icon = PathIcon::pixmap(kItems[i].icon, kIconSize,
                                              iconColor);
        painter.drawPixmap(QPointF(r.center().x() - kIconSize / 2.0,
                                   r.top() + 11),
                           icon);

        QFont f = font();
        f.setPixelSize(kLabelSize);
        f.setWeight(active ? QFont::DemiBold : QFont::Normal);
        painter.setFont(f);
        painter.setPen(active ? p.text1 : p.text3);
        painter.drawText(QRectF(r.left(), r.top() + 42, r.width(), 20),
                         Qt::AlignHCenter | Qt::AlignVCenter,
                         QString::fromUtf8(kItems[i].label));
    }
}

void NavigationRail::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    const int index = indexAt(event->pos());
    if (index >= 0) {
        m_active = index;
        update();
        emit pageSelected(kItems[index].page);
    }
    event->accept();
}

void NavigationRail::mouseMoveEvent(QMouseEvent *event)
{
    /* A touch-synthesized move carries no pointer -- it belongs to a finger
     * that is down or lifting -- and a stray one used to leave the hover
     * highlight stranded on the item.  Only a real mouse hovers. */
    if (event->source() != Qt::MouseEventSynthesizedByQt) {
        const int index = indexAt(event->pos());
        if (m_hover != index) {
            m_hover = index;
            update();
        }
    }
    QWidget::mouseMoveEvent(event);
}

void NavigationRail::mouseReleaseEvent(QMouseEvent *event)
{
    /* A touch-derived release leaves no pointer behind, so the highlight
     * has to go with the finger: Qt synthesizes the press/release pair from
     * the touch but never sends the leave that would clear it, and the item
     * would keep its hover fill for good.  A real mouse keeps the highlight
     * until it moves away, which is what leaveEvent() is for. */
    if (event->source() == Qt::MouseEventSynthesizedByQt && m_hover != -1) {
        m_hover = -1;
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void NavigationRail::leaveEvent(QEvent *event)
{
    if (m_hover != -1) {
        m_hover = -1;
        update();
    }
    QWidget::leaveEvent(event);
}
