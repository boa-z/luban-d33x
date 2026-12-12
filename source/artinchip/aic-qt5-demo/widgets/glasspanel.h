/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_GLASSPANEL_H
#define AIC_GLASSPANEL_H

#include <QWidget>

class QVBoxLayout;

class GlassPanel : public QWidget
{
    Q_OBJECT

public:
    explicit GlassPanel(const QString &title, QWidget *parent = nullptr);

    QVBoxLayout *contentLayout() const { return m_layout; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    QVBoxLayout *m_layout = nullptr;
};

#endif // AIC_GLASSPANEL_H
