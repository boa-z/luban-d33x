/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "statusbar.h"

#include <QDateTime>
#include <QFont>
#include <QLinearGradient>
#include <QPainter>

#include "services/wifiservice.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/pathicon.h"

namespace {

constexpr int kRightPadding = 24;

} // namespace

StatusBar::StatusBar(QWidget *parent)
    : QWidget(parent)
{
    setFixedHeight(Aic::Metrics::StatusHeight);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);

    connect(&SysInfoService::instance(), &SysInfoService::updated,
            this, [this](const SysInfo &info) {
                m_info = info;
                update();
            });
    m_info = SysInfoService::instance().info();

    /* The link indicator appears as soon as the station is up, so the bar
     * is seeded from the service and then follows its updates. */
    connect(&WifiService::instance(), &WifiService::statusChanged,
            this, [this]() {
                const WifiService::Status &status =
                        WifiService::instance().status();
                m_wifiConnected = status.state == WifiService::Connected;
                update();
            });
    m_wifiConnected = WifiService::instance().status().state
            == WifiService::Connected;
}

void StatusBar::setTitle(const QString &title)
{
    if (m_title == title)
        return;

    m_title = title;
    update();
}

void StatusBar::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient bg(0, 0, width(), height());
    bg.setColorAt(0.0, p.bg0);
    bg.setColorAt(1.0, p.bg1);
    painter.fillRect(rect(), bg);

    QPen line(p.border);
    line.setWidthF(1.0);
    painter.setPen(line);
    painter.drawLine(QPointF(0, height() - 0.5),
                     QPointF(width(), height() - 0.5));

    QFont titleFont = font();
    titleFont.setPixelSize(19);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(p.text1);
    painter.drawText(QRectF(24, 0, width() * 0.45, height()),
                     Qt::AlignLeft | Qt::AlignVCenter, m_title);

    QFont smallFont = font();
    smallFont.setPixelSize(13);
    smallFont.setWeight(QFont::Medium);
    painter.setFont(smallFont);

    const QFontMetrics fm(smallFont);
    int x = width() - kRightPadding;

    // Clock on the far right.
    const QString timeText = QDateTime::currentDateTime().toString(
        QStringLiteral("HH:mm"));
    const int timeWidth = fm.width(timeText);
    x -= timeWidth;
    painter.setPen(p.text1);
    painter.drawText(QRectF(x, 0, timeWidth, height()),
                     Qt::AlignVCenter | Qt::AlignRight, timeText);
    x -= 18;

    // Chip temperature.
    const QString tempText = QString::number(m_info.tempC, 'f', 1)
                             + QString::fromUtf8(" °C");
    const int tempWidth = fm.width(tempText);
    x -= tempWidth;
    painter.setPen(m_info.tempC >= 80.0 ? p.warning : p.text2);
    painter.drawText(QRectF(x, 0, tempWidth, height()),
                     Qt::AlignVCenter | Qt::AlignRight, tempText);
    x -= 22;
    painter.drawPixmap(QPointF(x, height() / 2.0 - 8),
                       PathIcon::pixmap(PathIcon::Temp, 16, p.text3));
    x -= 20;

    // CPU frequency.
    const QString freqText = QString::number(m_info.cpuFreqMHz / 1000.0, 'f', 2)
                             + QStringLiteral(" GHz");
    const int freqWidth = fm.width(freqText);
    x -= freqWidth;
    painter.setPen(p.text2);
    painter.drawText(QRectF(x, 0, freqWidth, height()),
                     Qt::AlignVCenter | Qt::AlignRight, freqText);
    x -= 22;
    painter.drawPixmap(QPointF(x, height() / 2.0 - 8),
                       PathIcon::pixmap(PathIcon::Cpu, 16, p.text3));

    // WiFi link, once there is one to report: the icon alone, and only
    // while the station is up.  The items to its right do not move when it
    // appears or goes away -- they are anchored to the right edge and this
    // one is built leftwards from them.
    if (m_wifiConnected) {
        /* Extra gap to the CPU readout: the two icons next to each other
         * read as one cluster. */
        x -= 30;
        painter.drawPixmap(QPointF(x, height() / 2.0 - 8),
                           PathIcon::pixmap(PathIcon::Wifi, 16, p.text3));
    }
}
