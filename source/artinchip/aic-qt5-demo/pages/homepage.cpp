/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "homepage.h"

#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "app/pagetypes.h"
#include "services/sysinfoservice.h"
#include "services/wifiservice.h"
#include "theme/thememanager.h"
#include "widgets/glasscard.h"
#include "widgets/statpill.h"

namespace {

QString formatUptime(qint64 seconds)
{
    const qint64 h = seconds / 3600;
    const qint64 m = (seconds % 3600) / 60;
    const qint64 s = seconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace

HomePage::HomePage(QWidget *parent)
    : PageBase(parent)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    QHBoxLayout *pills = new QHBoxLayout;
    pills->setSpacing(Aic::Metrics::Gap);
    m_freqPill = new StatPill(PathIcon::Cpu, QStringLiteral("CPU 频率"), p.accent);
    m_tempPill = new StatPill(PathIcon::Temp, QStringLiteral("芯片温度"), p.warning);
    m_memPill = new StatPill(PathIcon::Ram, QStringLiteral("内存占用"), p.success);
    m_uptimePill = new StatPill(PathIcon::Clock, QStringLiteral("运行时间"), p.accent2);
    pills->addWidget(m_freqPill);
    pills->addWidget(m_tempPill);
    pills->addWidget(m_memPill);
    pills->addWidget(m_uptimePill);
    root->addLayout(pills);

    QHBoxLayout *section = new QHBoxLayout;
    QLabel *sectionTitle = new QLabel(QStringLiteral("能力展示"), this);
    QFont sectionFont = sectionTitle->font();
    sectionFont.setPixelSize(17);
    sectionFont.setWeight(QFont::DemiBold);
    sectionTitle->setFont(sectionFont);
    section->addWidget(sectionTitle);
    section->addStretch();
    root->addLayout(section);

    QGridLayout *grid = new QGridLayout;
    grid->setSpacing(Aic::Metrics::Gap);

    struct CardDef {
        PathIcon::Icon icon;
        const char *title;
        const char *subtitle;
        QColor accent;
        int page;
    };

    const CardDef cards[] = {
        { PathIcon::Graph, "图形实验室", "ArtVG 2.5D 矢量、投影与混合",
          p.accent, PageArtVg },
        { PathIcon::Video, "影音中心", "视频硬解与音频播放",
          p.accent2, PageVideo },
        { PathIcon::Image, "硬件图库", "JPEG / PNG 硬件解码",
          p.success, PageGallery },
        { PathIcon::Chip, "系统信息", "C907 x2 + E907 实时遥测",
          p.warning, PageSystem },
        { PathIcon::Settings, "界面与主题", "深色 / 浅色主题与动效",
          p.accent, PageSettings },
        { PathIcon::Network, "无线网络", "AIC8800 SDIO",
          p.accent, PageWifi },
    };

    for (int i = 0; i < 6; i++) {
        GlassCard *card = new GlassCard(cards[i].icon,
                                        QString::fromUtf8(cards[i].title),
                                        QString::fromUtf8(cards[i].subtitle),
                                        cards[i].accent, this);
        if (cards[i].page == PageWifi)
            m_wifiCard = card;

        const int page = cards[i].page;
        connect(card, &GlassCard::clicked, this, [this, page]() {
            emit navigate(page);
        });
        grid->addWidget(card, i / 3, i % 3);
    }
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    root->addLayout(grid, 1);

    connect(&SysInfoService::instance(), &SysInfoService::updated,
            this, &HomePage::updateInfo);
    connect(&WifiService::instance(), &WifiService::statusChanged,
            this, &HomePage::syncWifi);
    updateInfo();
    syncWifi();
}

QString HomePage::title() const
{
    return QStringLiteral("概览");
}

void HomePage::onEnter()
{
    SysInfoService::instance().refresh();
    updateInfo();
}

void HomePage::updateInfo()
{
    if (!m_freqPill)
        return;

    const SysInfo &info = SysInfoService::instance().info();
    m_freqPill->setValue(QString::number(info.cpuFreqMHz / 1000.0, 'f', 2)
                         + QStringLiteral(" GHz"));
    m_tempPill->setValue(QString::number(info.tempC, 'f', 1)
                         + QString::fromUtf8(" °C"));
    m_memPill->setValue(QStringLiteral("%1 / %2 MB")
                            .arg(info.memUsedMB)
                            .arg(info.memTotalMB));
    m_uptimePill->setValue(formatUptime(info.uptimeSec));

    // Keep the page background under the refreshed pills opaque.
    update();
}

/* The card reports the same four states the wifi page's own headline
 * uses, so the two never disagree. */
void HomePage::syncWifi()
{
    if (!m_wifiCard)
        return;

    const WifiService::Status &status = WifiService::instance().status();

    QString badge;
    switch (status.state) {
    case WifiService::Connected:
        /* The state alone says nothing about the link; -100 is what the
         * service reports when the signal has not been read yet. */
        badge = status.rssi > -100
                ? QStringLiteral("已连接 · %1 dBm").arg(status.rssi)
                : QStringLiteral("已连接");
        break;
    case WifiService::Connecting:
        badge = QStringLiteral("连接中");
        break;
    case WifiService::ApMode:
        badge = QStringLiteral("配网中");
        break;
    default:
        badge = QStringLiteral("未连接");
        break;
    }

    m_wifiCard->setBadge(badge);
}
