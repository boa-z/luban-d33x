/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include <qpa/qplatformintegrationplugin.h>
#include "qdisplayintegration.h"

QT_BEGIN_NAMESPACE

class QDisplayIntegrationPlugin : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "aicdisplay.json")
public:
    QPlatformIntegration *create(const QString &system, const QStringList &paramList) override;
};

QPlatformIntegration *QDisplayIntegrationPlugin::create(const QString &system, const QStringList &paramList)
{
    if (!system.compare(QLatin1String("aicdisplay"), Qt::CaseInsensitive))
        return new QDisplayIntegration(paramList);

    return nullptr;
}

QT_END_NAMESPACE

#include "main.moc"
