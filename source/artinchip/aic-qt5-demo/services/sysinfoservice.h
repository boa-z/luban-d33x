/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_SYSINFOSERVICE_H
#define AIC_SYSINFOSERVICE_H

#include <QObject>
#include <QTimer>

struct SysInfo {
    int cpuFreqMHz = 0;
    qreal tempC = 0.0;
    int memUsedMB = 0;
    int memTotalMB = 0;
    int cmaUsedMB = 0;
    int cmaTotalMB = 0;
    qint64 uptimeSec = 0;
};

class SysInfoService : public QObject
{
    Q_OBJECT

public:
    static SysInfoService &instance();

    const SysInfo &info() const { return m_info; }
    void refresh();

signals:
    void updated(const SysInfo &info);

private:
    SysInfoService();

    static QString readText(const char *path);
    static int meminfoValue(const QString &text, const QString &key);

    SysInfo m_info;
    QTimer m_timer;
};

#endif // AIC_SYSINFOSERVICE_H
