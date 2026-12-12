/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_STATPILL_H
#define AIC_STATPILL_H

#include <QColor>
#include <QWidget>

#include "pathicon.h"

class StatPill : public QWidget
{
    Q_OBJECT

public:
    StatPill(PathIcon::Icon icon, const QString &label,
             const QColor &accent, QWidget *parent = nullptr);

    void setValue(const QString &value);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    PathIcon::Icon m_icon;
    QString m_label;
    QString m_value;
    QColor m_accent;
};

#endif // AIC_STATPILL_H
