/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "systempage.h"

#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSysInfo>
#include <QVBoxLayout>

#include "services/sysinfoservice.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/glasspanel.h"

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

void drawBlock(QPainter &p, const QRectF &r, const QString &title,
               const QString &subtitle, const QColor &color)
{
    QColor fill = color;
    fill.setAlpha(30);
    QColor border = color;
    border.setAlpha(140);

    QPainterPath path;
    path.addRoundedRect(r, 10, 10);
    p.fillPath(path, fill);
    p.setPen(QPen(border, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);

    /* Centre the two text lines vertically; tall blocks such as the
     * engine row would otherwise leave all the slack below the text. */
    const qreal textTop = r.top() + (r.height() - 42.0) / 2.0;

    QFont titleFont = p.font();
    titleFont.setPixelSize(18);
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    p.setPen(color);
    p.drawText(QRectF(r.left() + 6, textTop, r.width() - 12, 22),
               Qt::AlignCenter, title);

    QFont subFont = p.font();
    subFont.setPixelSize(14);
    subFont.setWeight(QFont::Normal);
    p.setFont(subFont);
    p.setPen(QColor(color.red(), color.green(), color.blue(), 190));
    p.drawText(QRectF(r.left() + 6, textTop + 24, r.width() - 12, 18),
               Qt::AlignCenter, subtitle);
}

} // namespace

SocDiagram::SocDiagram(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);
    setMinimumSize(420, 320);
}

void SocDiagram::paintEvent(QPaintEvent *)
{
    const Aic::Palette &palette = ThemeManager::instance().palette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), palette.card);

    // Draw in a fixed 560 x 420 design space and scale to fit.
    const qreal scale = qMin(width() / 560.0, height() / 420.0);
    p.translate((width() - 560 * scale) / 2.0,
                (height() - 420 * scale) / 2.0);
    p.scale(scale, scale);

    QColor cpuColor = palette.accent;
    QColor engineColor = palette.accent2;
    QColor memColor = palette.success;
    QColor ioColor = palette.warning;

    drawBlock(p, QRectF(20, 16, 150, 64), QStringLiteral("C907 #0"),
              QStringLiteral("RISC-V 1.2GHz"), cpuColor);
    drawBlock(p, QRectF(186, 16, 150, 64), QStringLiteral("C907 #1"),
              QStringLiteral("RISC-V SMP"), cpuColor);
    drawBlock(p, QRectF(408, 16, 130, 64), QStringLiteral("E907 RTSS"),
              QStringLiteral("AMP / rpmsg"), palette.danger);

    // Interconnect.
    QPainterPath bus;
    bus.addRoundedRect(QRectF(20, 104, 518, 26), 8, 8);
    QColor busFill = palette.text3;
    busFill.setAlpha(28);
    p.fillPath(bus, busFill);
    p.setPen(QPen(palette.border, 1.0));
    p.drawPath(bus);
    QFont busFont = p.font();
    busFont.setPixelSize(15);
    busFont.setWeight(QFont::DemiBold);
    p.setFont(busFont);
    p.setPen(palette.text2);
    p.drawText(QRectF(20, 104, 518, 26), Qt::AlignCenter,
               QStringLiteral("AXI / AHB  INTERCONNECT"));

    for (int i = 0; i < 3; i++) {
        const qreal x = 95 + i * 186;
        p.setPen(QPen(palette.border, 1.0));
        p.drawLine(QPointF(x, 80), QPointF(x, 104));
        p.drawLine(QPointF(x, 130), QPointF(x, 156));
    }

    drawBlock(p, QRectF(20, 156, 150, 86), QStringLiteral("ArtVG 1.0"),
              QStringLiteral("2.5D / Path / Blend"), engineColor);
    drawBlock(p, QRectF(186, 156, 150, 86), QStringLiteral("VE 5.1"),
              QStringLiteral("H.264 / JPEG / PNG"), engineColor);
    drawBlock(p, QRectF(352, 156, 186, 86), QStringLiteral("DE 2.0"),
              QStringLiteral("4 Layers x 4 Rects"), engineColor);

    // Engines to memory.
    p.setPen(QPen(palette.border, 1.0));
    p.drawLine(QPointF(95, 242), QPointF(95, 272));
    p.drawLine(QPointF(261, 242), QPointF(261, 272));
    p.drawLine(QPointF(445, 242), QPointF(445, 272));

    /* Each block is centred on the connector that enters it from above. */
    drawBlock(p, QRectF(20, 272, 150, 62), QStringLiteral("DDR"),
              QStringLiteral("256 MB"), memColor);
    drawBlock(p, QRectF(186, 272, 150, 62), QStringLiteral("CMA / DMA-BUF"),
              QStringLiteral("mpp heap"), memColor);
    drawBlock(p, QRectF(352, 272, 186, 62), QStringLiteral("Display"),
              QStringLiteral("1024x600"), memColor);

    /* Fan out from the memory row to the centres of the I/O blocks
     * below. */
    const qreal ioCenters[] = { 74.0, 198.0, 322.0, 465.0 };
    p.setPen(QPen(palette.border, 1.0));
    for (qreal x : ioCenters)
        p.drawLine(QPointF(x, 334), QPointF(x, 360));

    drawBlock(p, QRectF(20, 360, 108, 48), QStringLiteral("CSI / DVP"),
              QStringLiteral("Camera"), ioColor);
    drawBlock(p, QRectF(144, 360, 108, 48), QStringLiteral("USB"),
              QStringLiteral("Host / Device"), ioColor);
    drawBlock(p, QRectF(268, 360, 108, 48), QStringLiteral("SDIO"),
              QStringLiteral("WiFi"), ioColor);
    drawBlock(p, QRectF(392, 360, 146, 48), QStringLiteral("Audio / Eth"),
              QStringLiteral("Codec / GMAC"), ioColor);
}

SystemPage::SystemPage(QWidget *parent)
    : PageBase(parent)
{
    QHBoxLayout *root = new QHBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    GlassPanel *diagramPanel = new GlassPanel(QStringLiteral("SoC 拓扑"), this);
    diagramPanel->contentLayout()->addWidget(new SocDiagram(diagramPanel), 1);
    root->addWidget(diagramPanel, 1);

    GlassPanel *infoPanel = new GlassPanel(QStringLiteral("实时遥测"), this);
    infoPanel->setFixedWidth(292);
    QVBoxLayout *iv = infoPanel->contentLayout();

    m_freqValue = addRow(iv, QStringLiteral("CPU 频率"));
    m_tempValue = addRow(iv, QStringLiteral("芯片温度"));
    m_memValue = addRow(iv, QStringLiteral("内存"));
    m_cmaValue = addRow(iv, QStringLiteral("CMA"));
    m_uptimeValue = addRow(iv, QStringLiteral("运行时间"));
    addRow(iv, QStringLiteral("内核"))->setText(QSysInfo::kernelVersion());
    addRow(iv, QStringLiteral("Qt"))->setText(QString::fromLatin1(qVersion()));
    addRow(iv, QStringLiteral("平台"))->setText(QGuiApplication::platformName());

    if (QGuiApplication::primaryScreen()) {
        const QRect geo = QGuiApplication::primaryScreen()->geometry();
        addRow(iv, QStringLiteral("分辨率"))
            ->setText(QStringLiteral("%1 x %2").arg(geo.width()).arg(geo.height()));
    }
    iv->addStretch();

    root->addWidget(infoPanel);

    connect(&SysInfoService::instance(), &SysInfoService::updated,
            this, [this]() { updateInfo(); });
    updateInfo();
}

QString SystemPage::title() const
{
    return QStringLiteral("系统信息");
}

QLabel *SystemPage::addRow(QVBoxLayout *layout, const QString &key)
{
    QWidget *row = new QWidget(this);
    row->setAttribute(Qt::WA_NoSystemBackground, true);
    QHBoxLayout *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);

    QLabel *keyLabel = new QLabel(key, row);
    QFont keyFont = keyLabel->font();
    keyFont.setPixelSize(14);
    keyLabel->setFont(keyFont);

    QLabel *valueLabel = new QLabel(QStringLiteral("--"), row);
    QFont valueFont = valueLabel->font();
    valueFont.setPixelSize(17);
    valueFont.setWeight(QFont::DemiBold);
    valueLabel->setFont(valueFont);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    h->addWidget(keyLabel);
    h->addStretch();
    h->addWidget(valueLabel);
    layout->addWidget(row);
    m_values.append(valueLabel);

    return valueLabel;
}

void SystemPage::onEnter()
{
    SysInfoService::instance().refresh();
    updateInfo();
}

void SystemPage::updateInfo()
{
    if (!m_freqValue)
        return;

    const SysInfo &info = SysInfoService::instance().info();
    m_freqValue->setText(QString::number(info.cpuFreqMHz / 1000.0, 'f', 2)
                         + QStringLiteral(" GHz"));
    m_tempValue->setText(QString::number(info.tempC, 'f', 1)
                         + QString::fromUtf8(" °C"));
    m_memValue->setText(QStringLiteral("%1 / %2 MB")
                            .arg(info.memUsedMB)
                            .arg(info.memTotalMB));
    m_cmaValue->setText(QStringLiteral("%1 / %2 MB")
                            .arg(info.cmaUsedMB)
                            .arg(info.cmaTotalMB));
    m_uptimeValue->setText(formatUptime(info.uptimeSec));

    // Keep the panel surfaces under the refreshed labels opaque.
    update();
}
