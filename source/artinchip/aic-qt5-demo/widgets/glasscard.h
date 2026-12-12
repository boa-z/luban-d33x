/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_GLASSCARD_H
#define AIC_GLASSCARD_H

#include <QColor>
#include <QWidget>

#include "pathicon.h"

class GlassCard : public QWidget
{
    Q_OBJECT

public:
    GlassCard(PathIcon::Icon icon, const QString &title,
              const QString &subtitle, const QColor &accent,
              QWidget *parent = nullptr);

    void setBadge(const QString &badge);

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    PathIcon::Icon m_icon;
    QString m_title;
    QString m_subtitle;
    QString m_badge;
    QColor m_accent;
    bool m_hover = false;
    bool m_pressed = false;
};

#endif // AIC_GLASSCARD_H
