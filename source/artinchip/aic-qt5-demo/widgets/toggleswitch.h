/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_TOGGLESWITCH_H
#define AIC_TOGGLESWITCH_H

#include <QWidget>

class QVariantAnimation;

/* An on/off switch: a pill that fills with the accent when on, with a knob
 * that slides across.  Drawn rather than styled -- a QCheckBox indicator
 * cannot be moved inside its own background without an image per theme.
 * It is also taller than its track, so a finger has something to aim at. */
class ToggleSwitch : public QWidget
{
    Q_OBJECT

public:
    explicit ToggleSwitch(QWidget *parent = nullptr);

    bool isChecked() const { return m_on; }
    void setChecked(bool on);

signals:
    void toggled(bool on);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    bool m_on = false;
    /* Knob travel, 0 at the left end of the track and 1 at the right. */
    qreal m_pos = 0.0;
    QVariantAnimation *m_slide = nullptr;
};

#endif // AIC_TOGGLESWITCH_H
