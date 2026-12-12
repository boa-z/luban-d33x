/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "sysinfoservice.h"

#include <QFile>

SysInfoService &SysInfoService::instance()
{
    static SysInfoService service;
    return service;
}

SysInfoService::SysInfoService()
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &SysInfoService::refresh);
    m_timer.start();
    refresh();
}

QString SysInfoService::readText(const char *path)
{
    QFile file(QString::fromLatin1(path));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();

    return QString::fromLatin1(file.readAll()).trimmed();
}

int SysInfoService::meminfoValue(const QString &text, const QString &key)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (!line.startsWith(key + QLatin1Char(':')))
            continue;

        const QStringList parts = line.mid(key.size() + 1).split(
            QLatin1Char(' '), QString::SkipEmptyParts);
        if (!parts.isEmpty())
            return parts.first().toInt();
    }

    return 0;
}

void SysInfoService::refresh()
{
    SysInfo info;

    // cpufreq reports kHz, thermal reports millidegrees Celsius.
    info.cpuFreqMHz = readText(
        "/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq").toInt() / 1000;
    info.tempC = readText(
        "/sys/class/thermal/thermal_zone0/temp").toInt() / 1000.0;

    const QString meminfo = readText("/proc/meminfo");
    const int totalKb = meminfoValue(meminfo, QStringLiteral("MemTotal"));
    const int availKb = meminfoValue(meminfo, QStringLiteral("MemAvailable"));
    info.memTotalMB = totalKb / 1024;
    info.memUsedMB = qMax(0, (totalKb - availKb) / 1024);

    const int cmaTotalKb = meminfoValue(meminfo, QStringLiteral("CmaTotal"));
    const int cmaFreeKb = meminfoValue(meminfo, QStringLiteral("CmaFree"));
    info.cmaTotalMB = cmaTotalKb / 1024;
    info.cmaUsedMB = qMax(0, (cmaTotalKb - cmaFreeKb) / 1024);

    const QString uptime = readText("/proc/uptime");
    if (!uptime.isEmpty())
        info.uptimeSec = static_cast<qint64>(uptime.split(QLatin1Char(' ')).first()
                                                 .toDouble());

    m_info = info;
    emit updated(m_info);
}
