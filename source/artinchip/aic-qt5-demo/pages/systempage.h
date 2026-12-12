/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_SYSTEMPAGE_H
#define AIC_SYSTEMPAGE_H

#include <QVector>
#include <QWidget>

#include "pagebase.h"

class QLabel;

class SocDiagram : public QWidget
{
    Q_OBJECT

public:
    explicit SocDiagram(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};

class SystemPage : public PageBase
{
    Q_OBJECT

public:
    explicit SystemPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;

private:
    void updateInfo();
    QLabel *addRow(class QVBoxLayout *layout, const QString &key);

    QVector<QLabel *> m_values;
    QLabel *m_freqValue = nullptr;
    QLabel *m_tempValue = nullptr;
    QLabel *m_memValue = nullptr;
    QLabel *m_cmaValue = nullptr;
    QLabel *m_uptimeValue = nullptr;
};

#endif // AIC_SYSTEMPAGE_H
