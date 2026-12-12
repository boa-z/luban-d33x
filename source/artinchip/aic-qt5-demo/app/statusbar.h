/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_STATUSBAR_H
#define AIC_STATUSBAR_H

#include <QWidget>

#include "services/sysinfoservice.h"

class StatusBar : public QWidget
{
    Q_OBJECT

public:
    explicit StatusBar(QWidget *parent = nullptr);

    void setTitle(const QString &title);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    SysInfo m_info;
    /* Link state for the right-hand indicator. */
    bool m_wifiConnected = false;
};

#endif // AIC_STATUSBAR_H
