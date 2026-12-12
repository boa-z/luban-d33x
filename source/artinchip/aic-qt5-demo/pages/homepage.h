/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_HOMEPAGE_H
#define AIC_HOMEPAGE_H

#include "pagebase.h"

class GlassCard;
class StatPill;

class HomePage : public PageBase
{
    Q_OBJECT

public:
    explicit HomePage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;

signals:
    void navigate(int pageId);

private:
    void updateInfo();
    void syncWifi();

    GlassCard *m_wifiCard = nullptr;
    StatPill *m_freqPill = nullptr;
    StatPill *m_tempPill = nullptr;
    StatPill *m_memPill = nullptr;
    StatPill *m_uptimePill = nullptr;
};

#endif // AIC_HOMEPAGE_H
